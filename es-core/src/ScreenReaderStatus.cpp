#include "ScreenReaderStatus.h"

#if defined(KNULLI) && defined(_ENABLE_TTS_) && defined(__linux__)
#include "AudioManager.h"
#include "LocaleES.h"
#include "Log.h"
#include "Settings.h"
#include "TextToSpeech.h"
#include "utils/StringUtil.h"
#include "utils/TimeUtil.h"
#include "watchers/BatteryLevelWatcher.h"
#include <SDL.h>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

class ScreenReaderStatus::PowerListener
{
public:
	PowerListener()
	{
		mEventType = SDL_RegisterEvents(1);
		mWake = eventfd(0, EFD_CLOEXEC);
		mSocket = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
		if (mWake < 0 || mSocket < 0 || mEventType == static_cast<unsigned int>(-1))
			return;

		sockaddr_un address{};
		address.sun_family = AF_UNIX;
		std::strcpy(address.sun_path, path());
		unlink(path());
		if (bind(mSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
		{
			LOG(LogWarning) << "TTS: could not bind the system power listener";
			return;
		}
		mBound = true;
		chmod(path(), 0600);
		mThread = std::thread(&PowerListener::run, this);
	}

	~PowerListener()
	{
		if (mThread.joinable())
		{
			const uint64_t stop = 1;
			while (write(mWake, &stop, sizeof(stop)) < 0 && errno == EINTR)
			{
			}
			mThread.join();
		}
		if (mBound)
			unlink(path());
		if (mSocket >= 0)
			close(mSocket);
		if (mWake >= 0)
			close(mWake);
	}

	bool matches(unsigned int type) const { return mBound && mEventType == type; }

	char takeEvent()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		const char event = mPending;
		mPending = 0;
		return event;
	}

	void readyToSuspend()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		if (mClientLength)
		{
			const char done = 'D';
			sendto(mSocket, &done, sizeof(done), MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&mClient), mClientLength);
			mClientLength = 0;
		}
	}

private:
	static const char* path() { return "/var/run/knulli-reader-power.sock"; }

	void run()
	{
		pollfd events[] = {{mWake, POLLIN, 0}, {mSocket, POLLIN, 0}};
		for (;;)
		{
			if (poll(events, 2, -1) < 0)
			{
				if (errno == EINTR)
					continue;
				break;
			}
			if (events[0].revents || !(events[1].revents & POLLIN))
				break;

			sockaddr_un sender{};
			socklen_t length = sizeof(sender);
			char command = 0;
			if (recvfrom(mSocket, &command, sizeof(command), 0, reinterpret_cast<sockaddr*>(&sender), &length) != 1)
				continue;
			if (command != 'L' && command != 'U')
				continue;
			{
				std::lock_guard<std::mutex> lock(mMutex);
				mPending = command;
				mClient = sender;
				mClientLength = command == 'L' ? length : 0;
			}
			SDL_Event event{};
			event.type = mEventType;
			SDL_PushEvent(&event);
		}
	}

	bool mBound = false;
	int mWake = -1;
	int mSocket = -1;
	unsigned int mEventType = 0;
	std::thread mThread;
	std::mutex mMutex;
	char mPending = 0;
	sockaddr_un mClient{};
	socklen_t mClientLength = 0;
};

static Utils::Platform::BatteryInformation currentBattery()
{
	auto watcher = WatchersManager::GetComponent<BatteryLevelWatcher>();
	return watcher ? watcher->getBatteryInfo() : Utils::Platform::BatteryInformation{};
}

ScreenReaderStatus::ScreenReaderStatus() : mPowerListener(new PowerListener) {}
ScreenReaderStatus::~ScreenReaderStatus() = default;

bool ScreenReaderStatus::handleEvent(unsigned int type)
{
	if (type == BatteryLevelWatcher::readerEventType())
	{
		updateBattery();
		return true;
	}
	if (!mPowerListener->matches(type))
		return false;

	const auto event = mPowerListener->takeEvent();
	if (!event)
		return true;
	auto reader = TextToSpeech::getInstance();
	const auto description = reader->isEnabled() && AudioManager::isInitialized() ? describeScreen(event == 'L') : "";
	if (!description.empty())
		reader->say(description);

	mSuspendPending = event == 'L' && !description.empty();
	mAudioTail = 0;
	mSuspendDeadline = SDL_GetTicks() + 9300;
	if (event == 'L' && !mSuspendPending)
		mPowerListener->readyToSuspend();
	return true;
}

void ScreenReaderStatus::update()
{
	if (!mSuspendPending)
		return;

	const auto now = SDL_GetTicks();
	if (!TextToSpeech::getInstance()->isIdle())
		mAudioTail = 0;
	else if (!mAudioTail)
		mAudioTail = now + 85;

	if ((mAudioTail && SDL_TICKS_PASSED(now, mAudioTail)) || SDL_TICKS_PASSED(now, mSuspendDeadline))
	{
		mSuspendPending = false;
		mPowerListener->readyToSuspend();
	}
}

bool ScreenReaderStatus::waitingForSpeech() const
{
	return mSuspendPending;
}

std::string ScreenReaderStatus::describeBattery(const Utils::Platform::BatteryInformation& battery) const
{
	if (!battery.hasBattery || !battery.levelKnown)
		return _("Battery level unavailable");
	return Utils::String::format(_("Battery %d percent").c_str(), battery.level);
}

void ScreenReaderStatus::speakBattery() const
{
	TextToSpeech::getInstance()->say(describeBattery(currentBattery()));
}

std::string ScreenReaderStatus::describeScreen(bool locked) const
{
	const int mode = Settings::getInstance()->getInt(locked ? "TTSScreenLock" : "TTSScreenUnlock");
	std::vector<std::string> parts;
	if (mode == State || mode == All)
		parts.push_back(locked ? _("Screen locked") : _("Screen unlocked"));
	if (mode == Time || mode == TimeAndBattery || mode == All)
	{
		const auto now = time(nullptr);
		const auto local = localtime(&now);
		if (local && local->tm_year >= 100)
		{
			const auto time = Utils::Time::timeToString(now, Settings::ClockMode12() ? "%I:%M %p" : "%H:%M");
			parts.push_back(Utils::String::format(_("Time %s").c_str(), time.c_str()));
		}
		else
			parts.push_back(_("Time unavailable"));
	}
	if (mode == Battery || mode == TimeAndBattery || mode == All)
		parts.push_back(describeBattery(currentBattery()));
	return Utils::String::join(parts, ". ");
}

void ScreenReaderStatus::updateBattery()
{
	const auto battery = currentBattery();
	if (!battery.hasBattery)
		return;

	const auto settings = Settings::getInstance();
	const bool chargeChanged = mPreviousBattery.hasBattery && battery.powerKnown && mPreviousBattery.powerKnown &&
		battery.powerConnected != mPreviousBattery.powerConnected;
	const bool full = battery.powerConnected && (battery.isFull || (battery.levelKnown && battery.level == 100));
	const int threshold = settings->getInt("TTSLowBattery");
	const bool low = threshold > 0 && battery.levelKnown && !battery.isCharging &&
		!battery.powerConnected && battery.level <= threshold;
	const bool newlyFull = full && !mFullAnnounced && (chargeChanged || mPreviousBattery.hasBattery);
	const bool newlyLow = low && !mLowAnnounced;
	mPreviousBattery = battery;

	auto reader = TextToSpeech::getInstance();
	const bool canSpeak = reader->isEnabled() && AudioManager::isInitialized();
	if (canSpeak)
	{
		std::vector<std::string> parts;
		if (settings->getBool("TTSChargeAnnouncements"))
		{
			if (chargeChanged)
			{
				parts.push_back(battery.powerConnected ? _("Charging started") : _("Charging stopped"));
				parts.push_back(describeBattery(battery));
			}
			if (newlyFull)
				parts.push_back(_("Battery fully charged"));
		}
		if (newlyLow)
		{
			if (parts.empty())
				parts.push_back(describeBattery(battery));
			parts.push_back(_("Low battery"));
		}
		if (!parts.empty())
			reader->say(Utils::String::join(parts, ". "), mSuspendPending);
	}

	if (full)
		mFullAnnounced = true;
	else if (battery.powerKnown && !battery.powerConnected)
		mFullAnnounced = false;
	if (newlyLow && canSpeak)
		mLowAnnounced = true;
	else if (battery.powerConnected || battery.level > threshold + 3 || threshold == 0)
		mLowAnnounced = false;
}
#endif
