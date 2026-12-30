#pragma once
#ifndef ES_APP_TEXTTOSPEECH_H
#define ES_APP_TEXTTOSPEECH_H

#include <string>
#include <memory>

#if WIN32
#include <thread>
#include <mutex>
#include <list>
#include <condition_variable>
#endif

/*!
Singleton pattern. Call getInstance() to get an object.
*/
class TextToSpeech
{
public:
	enum SpeechParameter : int
	{
		MIN_RATE = 80, DEFAULT_RATE = 175,
#if defined(KNULLI)
		MAX_RATE = 900,
#else
		MAX_RATE = 450,
#endif
		MIN_PITCH = 0, DEFAULT_PITCH = 50, MAX_PITCH = 100,
		MIN_VOLUME = 10, DEFAULT_VOLUME = 100, MAX_VOLUME = 150
	};

	enum Punctuation { PUNCT_NONE, PUNCT_SOME, PUNCT_MOST, PUNCT_ALL };
	enum TypingEcho { ECHO_NONE, ECHO_CHARACTERS, ECHO_WORDS, ECHO_BOTH };
	enum Capitals { CAPS_NONE, CAPS_SAY, CAPS_PITCH };

	~TextToSpeech();
	static std::shared_ptr<TextToSpeech>& getInstance();

	bool isAvailable();
	bool isEnabled();
	void setAudioOutput(bool enabled);
	bool isIdle() const;
	bool wasJustAnnounced(const std::string& text) const;
	void enable(bool v, bool playSay = true);
	void setEnabledPreference(bool enabled);

	void setLanguage(const std::string language);
	void say(const std::string text, bool expand = false, const std::string lang = "");
	void stop();
	void sayListItem(const std::string& text, int index, int count);
	void sayFocus(const std::string& text);
	unsigned int focusRevision() const { return mFocusRevision; }
	std::string getListPosition(int index, int count) const;
	void sayCharacter(unsigned int character, bool expand = false, bool spellCapital = false);
	void signalBatteryAlert(bool high, const std::string& text, bool expand);

private:
	TextToSpeech();
	
	static std::weak_ptr<TextToSpeech> sInstance;

	bool m_isAvailable;
	bool m_enabled;
	std::string mLastText;
	unsigned int mFocusRevision = 0;

	void init();
	void deinit();
#if defined(_ENABLE_TTS_) && defined(KNULLI) && defined(__linux__)
	class SpeechPlayer;
	std::unique_ptr<SpeechPlayer> mSpeechPlayer;
#elif defined(_ENABLE_TTS_) && !defined(WIN32)
	void prepareSpeech(bool expand, int extraPitch = 0, bool spellCharacter = false);
#endif

#if WIN32
	void SpeakThread();

	std::thread*				mSpeakThread;
	std::mutex					mMutex;
	std::condition_variable		mEvent;
	bool						mShouldTerminate;

	class SpeakItem
	{
	public:
		std::string text;
		bool expand;
	};

	std::list<SpeakItem*>		mSpeechQueue;
#endif

};

#endif // ES_APP_TEXTTOSPEECH_H
