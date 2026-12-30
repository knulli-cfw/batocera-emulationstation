#include "TextToSpeech.h"
#include "Log.h"
#include "LocaleES.h"
#include "Settings.h"
#include "utils/StringUtil.h"

#if defined(_ENABLE_TTS_) && defined(KNULLI) && defined(__linux__)
#define KNULLI_SPEECH_PLAYER
#include <espeak/speak_lib.h>
#include <SDL_mixer.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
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
	explicit SpeechPlayer(int sampleRate) : mSampleRate(sampleRate), mWorker(&SpeechPlayer::run, this) {}

	~SpeechPlayer()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			mQuit = true;
		}
		mChanged.notify_one();
		mWorker.join();
		if (mAudio)
			SDL_FreeAudioStream(mAudio);
	}

	void setOutput(bool enabled)
	{
		if (!enabled)
			Mix_SetPostMix(nullptr, nullptr);

		int rate = 0;
		int channels = 0;
		Uint16 format = 0;
		{
			std::lock_guard<std::mutex> lock(mMutex);
			if (!enabled)
			{
				cancelLocked();
				if (mAudio)
					SDL_FreeAudioStream(mAudio);
				mAudio = nullptr;
			}
			else if (Mix_QuerySpec(&rate, &format, &channels))
			{
				mAudio = SDL_NewAudioStream(AUDIO_S16SYS, 1, mSampleRate, format, channels, rate);
				mFormat = format;
				mBufferLimit = rate * channels * (SDL_AUDIO_BITSIZE(format) / 8) * 70 / 1000;
			}
		}
		if (enabled && mAudio != nullptr)
			Mix_SetPostMix(&SpeechPlayer::mix, this);
		mChanged.notify_one();
	}

	void cancel()
	{
		{
			std::lock_guard<std::mutex> lock(mMutex);
			cancelLocked();
		}
		mChanged.notify_one();
	}

	bool idle()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		return mQueue.empty() && !mSynthesizing && (!mAudio || SDL_AudioStreamAvailable(mAudio) <= 0);
	}

	void setVoice(const std::string& voice)
	{
		if (!voice.empty())
			mVoice = voice;
	}

	void speak(std::string text, bool expand, int extraPitch = 0, unsigned int character = 0, int frequency = 0)
	{
		const auto settings = Settings::getInstance();
		const int rate = std::max<int>(MIN_RATE, std::min<int>(MAX_RATE, settings->getInt("TTSRate")));
		const int pitch = std::max<int>(MIN_PITCH, std::min<int>(MAX_PITCH, settings->getInt("TTSPitch")));
		const int volume = std::max<int>(MIN_VOLUME, std::min<int>(MAX_VOLUME, settings->getInt("TTSVolume")));
		const int punctuation = character ? PUNCT_ALL : settings->getInt("TTSPunctuation");
		{
			std::lock_guard<std::mutex> lock(mMutex);
			if (!expand)
				cancelLocked();
			mQueue.push_back({std::move(text), mVoice, rate, std::min<int>(MAX_PITCH, pitch + extraPitch),
				volume, punctuation, character, frequency});
		}
		mChanged.notify_one();
	}

private:
	struct Utterance
	{
		std::string text;
		std::string voice;
		int rate;
		int pitch;
		int volume;
		int punctuation;
		unsigned int character;
		int frequency;
	};

	void cancelLocked()
	{
		++mGeneration;
		mQueue.clear();
		if (mAudio)
			SDL_AudioStreamClear(mAudio);
	}

	static void mix(void* userdata, Uint8* output, int length)
	{
		auto& player = *static_cast<SpeechPlayer*>(userdata);
		int bytesRead = 0;
		{
			std::lock_guard<std::mutex> lock(player.mMutex);
			Uint8 speech[4096];
			for (int offset = 0; player.mAudio && offset < length;)
			{
				const auto count = SDL_AudioStreamGet(player.mAudio, speech,
					std::min<int>(sizeof(speech), length - offset));
				if (count <= 0)
					break;
				SDL_MixAudioFormat(output + offset, speech, player.mFormat, count, SDL_MIX_MAXVOLUME);
				offset += count;
				bytesRead += count;
			}
		}
		if (bytesRead > 0)
			player.mChanged.notify_one();
	}

	static int synthCallback(short* pcm, int count, espeak_EVENT*)
	{
		if (sSynthesizer == nullptr)
			return 1;
		return sSynthesizer->writeSamples(pcm, count);
	}

	int writeSamples(short* pcm, int count)
	{
		std::unique_lock<std::mutex> lock(mMutex);
		mChanged.wait(lock, [this]
		{
			return mQuit || mWriting != mGeneration || !mAudio || SDL_AudioStreamAvailable(mAudio) < mBufferLimit;
		});
		if (mQuit || mWriting != mGeneration || !mAudio)
			return 1;
		if (pcm && count > 0)
			return SDL_AudioStreamPut(mAudio, pcm, count * sizeof(*pcm)) != 0;
		return 0;
	}

	void synthesize(const Utterance& speech)
	{
		if (speech.frequency)
		{
			const int toneLength = mSampleRate * 120 / 1000;
			const int ramp = std::max(1, mSampleRate / 100);
			std::vector<short> pcm(toneLength + mSampleRate * 35 / 1000, 0);
			const double phase = 6.283185307179586 * speech.frequency / mSampleRate;
			for (int i = 0; i < toneLength; ++i)
			{
				const auto envelope = std::min({i, toneLength - i, ramp}) / static_cast<double>(ramp);
				pcm[i] = static_cast<short>(5600 * envelope * std::sin(i * phase));
			}
			if (writeSamples(pcm.data(), static_cast<int>(pcm.size())) || speech.text.empty())
				return;
		}

		if (speech.voice != mCurrentVoice && espeak_SetVoiceByName(speech.voice.c_str()) == EE_OK)
			mCurrentVoice = speech.voice;
		espeak_SetParameter(espeakRATE, speech.rate, 0);
		espeak_SetParameter(espeakPITCH, speech.pitch, 0);
		espeak_SetParameter(espeakVOLUME, speech.volume, 0);
		espeak_SetParameter(espeakCAPITALS, 0, 0);
		if (speech.punctuation == PUNCT_SOME || speech.punctuation == PUNCT_MOST)
		{
			espeak_SetPunctuationList(speech.punctuation == PUNCT_SOME ? L"@#%&*/\\_+=<>" :
				L"@#%&*/\\_+=<>!?.,:;()[]{}\"'-$^~\x60|\u2026\u2013\u2014\u2018\u2019\u201c\u201d");
			espeak_SetParameter(espeakPUNCTUATION, espeakPUNCT_SOME, 0);
		}
		else
			espeak_SetParameter(espeakPUNCTUATION, speech.punctuation == PUNCT_ALL ? espeakPUNCT_ALL : espeakPUNCT_NONE, 0);

		if (speech.character)
			espeak_Char(static_cast<wchar_t>(speech.character));
		else
			espeak_Synth(speech.text.c_str(), speech.text.size() + 1, 0, POS_CHARACTER, 0, espeakCHARS_UTF8, nullptr, nullptr);
	}

	void run()
	{
		sSynthesizer = this;
		espeak_SetSynthCallback(&SpeechPlayer::synthCallback);
		std::unique_lock<std::mutex> lock(mMutex);
		for (;;)
		{
			mChanged.wait(lock, [this] { return mQuit || (mAudio && !mQueue.empty()); });
			if (mQuit)
				break;
			auto speech = std::move(mQueue.front());
			mQueue.pop_front();
			mWriting = mGeneration;
			mSynthesizing = true;
			lock.unlock();
			synthesize(speech);
			lock.lock();
			if (mWriting == mGeneration && mAudio)
				SDL_AudioStreamFlush(mAudio);
			mSynthesizing = false;
		}
		sSynthesizer = nullptr;
	}

	static thread_local SpeechPlayer* sSynthesizer;
	const int mSampleRate;
	std::string mVoice = "default";
	std::string mCurrentVoice;
	std::deque<Utterance> mQueue;
	std::mutex mMutex;
	std::condition_variable mChanged;
	SDL_AudioStream* mAudio = nullptr;
	Uint16 mFormat = AUDIO_S16SYS;
	int mBufferLimit = 0;
	uint64_t mGeneration = 0;
	uint64_t mWriting = 0;
	bool mSynthesizing = false;
	bool mQuit = false;
	std::thread mWorker;
};

thread_local TextToSpeech::SpeechPlayer* TextToSpeech::SpeechPlayer::sSynthesizer = nullptr;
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
	const int sampleRate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 20, nullptr, espeakINITIALIZE_DONT_EXIT);
	m_isAvailable = sampleRate > 0;
	if (m_isAvailable)
		mSpeechPlayer.reset(new SpeechPlayer(sampleRate));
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
	mSpeechPlayer->setOutput(false);
	mSpeechPlayer.reset();
	espeak_Terminate();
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

void TextToSpeech::setAudioOutput(bool enabled)
{
#ifdef KNULLI_SPEECH_PLAYER
	if (mSpeechPlayer)
		mSpeechPlayer->setOutput(enabled);
#endif
}

bool TextToSpeech::isIdle() const
{
#ifdef KNULLI_SPEECH_PLAYER
	return !mSpeechPlayer || mSpeechPlayer->idle();
#else
	return true;
#endif
}

bool TextToSpeech::wasJustAnnounced(const std::string& text) const
{
	return !text.empty() && (mLastText == text || mLastText.compare(0, text.size() + 2, text + ". ") == 0);
}

void TextToSpeech::signalBatteryAlert(bool high, const std::string& text, bool expand)
{
#ifdef KNULLI_SPEECH_PLAYER
	if (m_isAvailable)
	{
		const std::string spokenText = m_enabled ? text : "";
		if (!expand && !spokenText.empty())
			mLastText = spokenText;
		mSpeechPlayer->speak(spokenText, expand, 0, 0, high ? 820 : 440);
	}
#else
	say(text, expand);
#endif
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
	sayFocus(position.empty() ? text : text + ". " + position);
}

void TextToSpeech::sayFocus(const std::string& text)
{
	if (m_enabled)
		++mFocusRevision;
	say(text);
}

void TextToSpeech::say(const std::string text, bool expand, const std::string lang)
{
	if (!m_isAvailable || !m_enabled || text.empty())
		return;

	if (!expand)
		mLastText = text;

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
	const int volume = std::max<int>(MIN_VOLUME, std::min<int>(MAX_VOLUME, settings->getInt("TTSVolume")));

	// Scarab's eSpeak uses Sonic internally above 450, before sending samples to ALSA.
	espeak_SetParameter(espeakRATE, rate, 0);
	espeak_SetParameter(espeakPITCH, std::min<int>(MAX_PITCH, pitch + extraPitch), 0);
	espeak_SetParameter(espeakVOLUME, volume, 0);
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

void TextToSpeech::sayCharacter(unsigned int character, bool expand, bool spellCapital)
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
	const auto capitals = spellCapital ? CAPS_SAY : Settings::getInstance()->getInt("TTSCapitals");
	const bool uppercase = lower != character;

	if (uppercase && capitals == CAPS_SAY)
	{
		say(_("CAPITAL"), expand);
		expand = true;
	}

	const int extraPitch = uppercase && capitals == CAPS_PITCH ? 20 : 0;
#ifdef KNULLI_SPEECH_PLAYER
	mSpeechPlayer->speak({}, expand, extraPitch, lower);
#else
	prepareSpeech(expand, extraPitch, true);
	if (espeak_Char(static_cast<wchar_t>(lower)) != EE_OK)
		LOG(LogError) << "TTS::sayCharacter() - Failed";
#endif
#else
	say(Utils::String::unicode2Chars(character), expand);
#endif
}
