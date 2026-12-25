#include "TextToSpeech.h"
#include "Log.h"
#include "LocaleES.h"
#include "Settings.h"
#include "utils/StringUtil.h"

#if defined(_ENABLE_TTS_) && defined(KNULLI) && defined(__linux__)
#define KNULLI_SPEECH_PLAYER
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#elif WIN32
#include "SystemConf.h"
#include <sapi.h>
#include <sphelper.h>
#include <thread>

#pragma comment(lib, "sapi.lib")

void TextToSpeech::SpeakThread()
{
	if (FAILED(::CoInitializeEx(NULL, COINITBASE_MULTITHREADED)))
		return;

	ISpVoice* pVoice = NULL;
	HRESULT hr = CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL, IID_ISpVoice, (void **)&pVoice);
	if (!SUCCEEDED(hr))
		return;

	m_isAvailable = true;
	
	while (true)
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mEvent.wait(lock, [this]() { return mShouldTerminate || !mSpeechQueue.empty(); });

		if (mShouldTerminate)
			break;

		SpeakItem* item = nullptr;

		if (!mSpeechQueue.empty())
		{
			item = mSpeechQueue.front();
			mSpeechQueue.pop_front();
		}

		lock.unlock();

		if (item != nullptr)
		{
			pVoice->Speak(Utils::String::convertToWideString(item->text).c_str(), SPF_ASYNC | SPF_IS_XML | (item->expand ? 0 : SPF_PURGEBEFORESPEAK), NULL);
			delete item;
		}
	}

	pVoice->Pause();
	pVoice->Release();
}
#elif defined(_ENABLE_TTS_)
#include <espeak/speak_lib.h>
#include <algorithm>
#include <cwctype>
#endif

std::weak_ptr<TextToSpeech> TextToSpeech::sInstance;

#ifdef KNULLI_SPEECH_PLAYER
class TextToSpeech::SpeechPlayer
{
public:
	static constexpr const char* program = "/usr/bin/espeak";

	SpeechPlayer() : mWorker(&SpeechPlayer::run, this) {}

	~SpeechPlayer()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			mQuit = true;
		}
		mChanged.notify_one();
		mWorker.join();
	}

	void cancel()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			mQueue.clear();
			mCancel = true;
		}
		mChanged.notify_one();
	}

	void setVoice(const std::string& voice)
	{
		if (!voice.empty())
			mVoice = voice;
	}

	void speak(std::string text, bool expand, int extraPitch = 0, bool spellCharacter = false)
	{
		const auto settings = Settings::getInstance();
		const int rate = std::max<int>(MIN_RATE, std::min<int>(MAX_RATE, settings->getInt("TTSRate")));
		const int pitch = std::max<int>(MIN_PITCH, std::min<int>(MAX_PITCH, settings->getInt("TTSPitch")));
		const int punctuation = spellCharacter ? PUNCT_ALL : settings->getInt("TTSPunctuation");
		std::string punctuationOption;
		switch (punctuation)
		{
		case PUNCT_SOME: punctuationOption = "--punct=@#%&*/\\_+=<>"; break;
		case PUNCT_MOST:
			punctuationOption = "--punct=@#%&*/\\_+=<>!?.,:;()[]{}\"'-$^~\x60|\u2026\u2013\u2014\u2018\u2019\u201c\u201d";
			break;
		case PUNCT_ALL: punctuationOption = "--punct"; break;
		}

		{
			std::lock_guard<std::mutex> lock(mMutex);
			if (!expand)
			{
				mQueue.clear();
				mCancel = true;
			}
			mQueue.push_back({std::move(text), mVoice, std::to_string(rate), std::to_string(std::min<int>(MAX_PITCH, pitch + extraPitch)),
				std::move(punctuationOption), spellCharacter});
		}
		mChanged.notify_one();
	}

private:
	struct Utterance
	{
		std::string text, voice, rate, pitch, punctuation;
		bool spellCharacter;
	};

	static pid_t start(Utterance& speech)
	{
		// Pass the text through stdin so typed text does not appear in the argument list.
		const int input = memfd_create("espeak-input", MFD_CLOEXEC);
		if (input < 0)
			return -1;

		size_t offset = 0;
		while (offset < speech.text.size())
		{
			const auto written = write(input, speech.text.data() + offset, speech.text.size() - offset);
			if (written < 0 && errno == EINTR)
				continue;
			if (written <= 0)
				break;
			offset += written;
		}

		pid_t child = -1;
		posix_spawn_file_actions_t actions;
		if (offset == speech.text.size() && lseek(input, 0, SEEK_SET) == 0 &&
			posix_spawn_file_actions_init(&actions) == 0)
		{
			const char* args[13] = {program, "--stdin", "-b1", "-v", speech.voice.c_str(),
				"-s", speech.rate.c_str(), "-p", speech.pitch.c_str()};
			size_t count = 9;
			if (!speech.punctuation.empty())
				args[count++] = speech.punctuation.c_str();
			if (speech.spellCharacter)
				args[count++] = "-m";
			if (posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO) == 0 &&
				posix_spawn(&child, program, &actions, nullptr, const_cast<char* const*>(args), environ) != 0)
				child = -1;
			posix_spawn_file_actions_destroy(&actions);
		}
		close(input);
		return child;
	}

	static pid_t reap(pid_t child, int options)
	{
		pid_t result;
		do
		{
			result = waitpid(child, nullptr, options);
		} while (result == -1 && errno == EINTR);
		return result;
	}

	void run()
	{
		pid_t child = -1;
		std::unique_lock<std::mutex> lock(mMutex);
		for (;;)
		{
			if (mCancel || mQuit)
			{
				mCancel = false;
				lock.unlock();
				// Stop the active playback regardless of eSpeak's reported busy state.
				if (child > 0 && reap(child, WNOHANG) == 0)
				{
					kill(child, SIGKILL);
					reap(child, 0);
				}
				child = -1;
				lock.lock();
				if (mQuit)
					return;
				continue;
			}

			if (child > 0)
			{
				if (reap(child, WNOHANG) == 0)
					mChanged.wait_for(lock, std::chrono::milliseconds(15), [this] { return mCancel || mQuit; });
				else
					child = -1;
			}
			else if (mQueue.empty())
				mChanged.wait(lock, [this] { return mCancel || mQuit || !mQueue.empty(); });
			else
			{
				auto speech = std::move(mQueue.front());
				mQueue.pop_front();
				lock.unlock();
				child = start(speech);
				if (child < 0)
					LOG(LogError) << "TTS: could not start eSpeak";
				lock.lock();
			}
		}
	}

	std::string mVoice = "default";
	std::deque<Utterance> mQueue;
	std::mutex mMutex;
	std::condition_variable mChanged;
	bool mCancel = false;
	bool mQuit = false;
	std::thread mWorker;
};
#endif

TextToSpeech::TextToSpeech()
{
	m_isAvailable = false;
	m_enabled = false;

	init();
}

TextToSpeech::~TextToSpeech()
{
	deinit();
}

std::shared_ptr<TextToSpeech> & TextToSpeech::getInstance()
{
	//check if an TextToSpeech instance is already created, if not create one
	static std::shared_ptr<TextToSpeech> sharedInstance = sInstance.lock();
	if (sharedInstance == nullptr) 
	{
		sharedInstance.reset(new TextToSpeech);
		sInstance = sharedInstance;
	}
	return sharedInstance;
}

void TextToSpeech::init()
{
	if (m_isAvailable)
		return;

#if WIN32
	m_isAvailable = false;
	mShouldTerminate = false;
	mSpeakThread = new std::thread(&TextToSpeech::SpeakThread, this);
#elif defined(KNULLI_SPEECH_PLAYER)
	m_isAvailable = access(SpeechPlayer::program, X_OK) == 0;
	if (m_isAvailable)
		mSpeechPlayer.reset(new SpeechPlayer);
#elif defined(_ENABLE_TTS_)
	m_isAvailable = espeak_Initialize(AUDIO_OUTPUT_PLAYBACK, 0, nullptr, espeakINITIALIZE_DONT_EXIT) > 0;
#endif
#if defined(_ENABLE_TTS_) && !defined(WIN32)
	if (!m_isAvailable)
		return;
	
	char* envv = getenv("LANGUAGE");
	if (envv != nullptr && std::string(envv).length() >= 4) 
		setLanguage(envv);
	else
	{
		envv = getenv("LANG");
		if (envv != nullptr && std::string(envv).length() >= 4)					
			setLanguage(envv);					
	}	
#endif
}

void TextToSpeech::deinit()
{
	if (!m_isAvailable)
		return;

	m_isAvailable = false;
	m_enabled = false;

#if WIN32

	if (mSpeakThread != nullptr)
	{
		mShouldTerminate = true;

		mEvent.notify_all();

		mSpeakThread->join();
		delete mSpeakThread;
		mSpeakThread = nullptr;
	}
#elif defined(KNULLI_SPEECH_PLAYER)
	mSpeechPlayer.reset();
#elif defined(_ENABLE_TTS_)
	espeak_Cancel();
	if (espeak_Terminate() != EE_OK) {
		LOG(LogError) << "TTS::deinit() - Failed to terminate";
	}
#endif
}

bool TextToSpeech::isAvailable()
{
	return m_isAvailable;
}

bool TextToSpeech::isEnabled()
{
	return m_enabled;
}

void TextToSpeech::enable(bool v, bool playSay) 
{
	if (v == m_enabled)
		return;
	
	if (m_isAvailable && playSay)
	{
		m_enabled = true; // Force
		say(v ? _("SCREEN READER ENABLED") : _("SCREEN READER DISABLED"));
	}
	else if (!v)
		stop();

	m_enabled = v;
}

void TextToSpeech::stop()
{
	if (!m_isAvailable)
		return;

#if WIN32
	say(" ");
#elif defined(KNULLI_SPEECH_PLAYER)
	mSpeechPlayer->cancel();
#elif defined(_ENABLE_TTS_)
	espeak_Cancel();
#endif
}

void TextToSpeech::setEnabledPreference(bool enabled)
{
	if (!isAvailable())
		return;

	enable(enabled);
	auto settings = Settings::getInstance();
	settings->setBool("TTS", enabled);
	settings->saveFile();
}

void TextToSpeech::setLanguage(const std::string language) 
{
	if (m_isAvailable == false)
		return;

#ifdef _ENABLE_TTS_
	std::string voice = "default";
	std::string language_part1 = language.substr(0, 5);

	// espeak --voices
	//if(language_part1 == "ar_YE") voice = "";
	if (language_part1 == "ca_ES") voice = "catalan";
	if (language_part1 == "cy_GB") voice = "welsh";
	if (language_part1 == "de_DE") voice = "german";
	if (language_part1 == "el_GR") voice = "greek";
	if (language_part1 == "es_ES") voice = "spanish";
	if (language_part1 == "es_MX") voice = "spanish-latin-am";
	//if(language_part1 == "eu_ES") voice = "";
	if (language_part1 == "fi_FI") voice = "finnish";
	if (language_part1 == "fr_FR") voice = "french";
	if (language_part1 == "hu_HU") voice = "hungarian";
	if (language_part1 == "id_ID") voice = "";
	if (language_part1 == "it_IT") voice = "italian";
	//if(language_part1 == "ja_JP") voice = "";
	//if(language_part1 == "ko_KR") voice = "";
	if (language_part1 == "nb_NO") voice = "norwegian";
	if (language_part1 == "nl_NL") voice = "dutch";
	if (language_part1 == "nn_NO") voice = "norwegian";
	//if(language_part1 == "oc_FR") voice = "";
	if (language_part1 == "pl_PL") voice = "polish";
	if (language_part1 == "pt_BR") voice = "brazil";
	if (language_part1 == "pt_PT") voice = "portugal";
	if (language_part1 == "ru_RU") voice = "russian";
	//if (language_part1 == "sk_SK") voice = "";
	if (language_part1 == "sv_SE") voice = "swedish";
	if (language_part1 == "tr_TR") voice = "turkish";
	//if(language_part1 == "uk_UA") voice = "";
	if (language_part1 == "zh_CN") voice = "Mandarin"; // or cantonese ?
	if (language_part1 == "zh_TW") voice = "Mandarin"; // or cantonese ?

#ifdef KNULLI_SPEECH_PLAYER
	stop();
	mSpeechPlayer->setVoice(voice);
#else
	// Legacy eSpeak changes the voice immediately, outside of the synthesis queue.
	stop();
	if (espeak_SetVoiceByName(voice.c_str()) == EE_OK) {
		LOG(LogInfo) << "TTS::setLanguage() - set to " << language_part1 << " (" << voice << ")";
	}
	else {
		LOG(LogError) << "TTS::setLanguage() - Failed with " << language_part1 << " (" << voice << ")";
	}
#endif
#endif
}

std::string TextToSpeech::getListPosition(int index, int count) const
{
	if (!m_enabled || index < 0 || index >= count || !Settings::getInstance()->getBool("TTSListPosition"))
		return {};

	return Utils::String::format(_("%d of %d").c_str(), index + 1, count);
}

void TextToSpeech::sayListItem(const std::string& text, int index, int count)
{
	if (!m_enabled || text.empty())
		return;

	const auto position = getListPosition(index, count);
	say(position.empty() ? text : text + ". " + position);
}

void TextToSpeech::say(const std::string text, bool expand, const std::string lang)
{
	if (!m_isAvailable || !m_enabled || text.empty())
		return;

#if WIN32
	std::string language = lang;
	if (language.empty())
		language = SystemConf::getInstance()->get("system.language");
		
	if (language.empty() || language == "en")
		language = "en-US";

	std::string full = "<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='" + language + "'>" + text + "</speak>";
		
	std::unique_lock<std::mutex> lock(mMutex);

	if (!expand)
		mSpeechQueue.clear();

	SpeakItem* item = new SpeakItem();
	item->text = full;
	item->expand = expand;
	mSpeechQueue.push_back(item);

	mEvent.notify_one();

#elif defined(KNULLI_SPEECH_PLAYER)
	mSpeechPlayer->speak(text, expand);
#elif defined(_ENABLE_TTS_)

	prepareSpeech(expand);

	if (espeak_Synth(text.c_str(),
		text.size() + 1,
		0,
		POS_CHARACTER,
		0,
		espeakCHARS_UTF8,
		NULL,
		NULL) != EE_OK) {
		LOG(LogError) << "TTS::say() - Failed";
	}	
#endif
}

#if defined(_ENABLE_TTS_) && !defined(WIN32) && !defined(KNULLI_SPEECH_PLAYER)
void TextToSpeech::prepareSpeech(bool expand, int extraPitch, bool spellCharacter)
{
	if (!expand)
		stop();

	auto settings = Settings::getInstance();
	const int rate = std::max<int>(MIN_RATE, std::min<int>(MAX_RATE, settings->getInt("TTSRate")));
	const int pitch = std::max<int>(MIN_PITCH, std::min<int>(MAX_PITCH, settings->getInt("TTSPitch")));

	// Scarab's eSpeak uses Sonic internally above 450, before sending samples to ALSA.
	espeak_SetParameter(espeakRATE, rate, 0);
	espeak_SetParameter(espeakPITCH, std::min<int>(MAX_PITCH, pitch + extraPitch), 0);
	espeak_SetParameter(espeakCAPITALS, 0, 0);

	// An isolated key or character under the caret must be identifiable even
	// when punctuation is suppressed in the surrounding text.
	const auto punctuation = spellCharacter ? PUNCT_ALL : settings->getInt("TTSPunctuation");
	switch (punctuation)
	{
	case PUNCT_SOME:
	case PUNCT_MOST:
		espeak_SetPunctuationList(punctuation == PUNCT_SOME ? L"@#%&*/\\_+=<>"
			: L"@#%&*/\\_+=<>!?.,:;()[]{}\"'-$^~`|\u2026\u2013\u2014\u2018\u2019\u201c\u201d");
		espeak_SetParameter(espeakPUNCTUATION, espeakPUNCT_SOME, 0);
		break;
	case PUNCT_ALL:
		espeak_SetParameter(espeakPUNCTUATION, espeakPUNCT_ALL, 0);
		break;
	default:
		espeak_SetParameter(espeakPUNCTUATION, espeakPUNCT_NONE, 0);
		break;
	}
}
#endif

void TextToSpeech::sayCharacter(unsigned int character, bool expand)
{
	if (!m_isAvailable || !m_enabled)
		return;

	switch (character)
	{
	case ' ': say(_("SPACE"), expand); return;
	case '\t': say(_("TAB"), expand); return;
	case '\n':
	case '\r': say(_("NEW LINE"), expand); return;
	}

#if defined(_ENABLE_TTS_) && !defined(WIN32)
	const auto lower = std::towlower(character);
	const auto capitals = Settings::getInstance()->getInt("TTSCapitals");
	const bool uppercase = lower != character;

	if (uppercase && capitals == CAPS_SAY)
	{
		say(_("CAPITAL"), expand);
		expand = true;
	}

	const int extraPitch = uppercase && capitals == CAPS_PITCH ? 20 : 0;
#ifdef KNULLI_SPEECH_PLAYER
	mSpeechPlayer->speak("<say-as interpret-as=\"tts:char\">&#" + std::to_string(lower) + ";</say-as>",
		expand, extraPitch, true);
#else
	prepareSpeech(expand, extraPitch, true);
	if (espeak_Char(static_cast<wchar_t>(lower)) != EE_OK)
		LOG(LogError) << "TTS::sayCharacter() - Failed";
#endif
#else
	say(Utils::String::unicode2Chars(character), expand);
#endif
}
