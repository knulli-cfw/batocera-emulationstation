#include "components/TextEditComponent.h"

#include "resources/Font.h"
#include "utils/StringUtil.h"
#include "LocaleES.h"
#include "Window.h"
#include "TextToSpeech.h"
#include "Settings.h"
#include <algorithm>
#include <cwctype>

#define TEXT_PADDING_HORIZ 10
#define TEXT_PADDING_VERT 2

#define CURSOR_REPEAT_START_DELAY 500
#define CURSOR_REPEAT_SPEED 28 // lower is faster

#define BLINKTIME	1000

TextEditComponent::TextEditComponent(Window* window, bool privateText) : GuiComponent(window),
	mBox(window, ":/textinput_ninepatch.png"), mFocused(false), 
	mScrollOffset(0.0f, 0.0f), mCursor(0), mEditing(false), mFont(Font::get(FONT_SIZE_MEDIUM, FONT_PATH_LIGHT)), 
	mCursorRepeatDir(0), mPrivateText(privateText)
{
	mBlinkTime = 0;
	mDeferTextInputStart = false;

	auto theme = ThemeData::getMenuTheme();
	mBox.setImagePath(ThemeData::getMenuTheme()->Icons.textinput_ninepatch);

	addChild(&mBox);
	
	onFocusLost();

	setSize(4096, mFont->getHeight() + TEXT_PADDING_VERT);
}

TextEditComponent::~TextEditComponent()
{
	mWindow->unregisterPostedFunctions(this);
}

void TextEditComponent::onFocusGained()
{
	mFocused = true;
	mBox.setImagePath(ThemeData::getMenuTheme()->Icons.textinput_ninepatch_active);	

	if (isShowing())
		announceText();

	mWindow->postToUiThread([this]() { startEditing(); }, this);
}

void TextEditComponent::onFocusLost()
{
	mFocused = false;
	mBox.setImagePath(ThemeData::getMenuTheme()->Icons.textinput_ninepatch);
	
	mWindow->postToUiThread([this]() { stopEditing(); }, this);
}

void TextEditComponent::onSizeChanged()
{
	GuiComponent::onSizeChanged();
	mBox.fitTo(mSize, Vector3f::Zero(), Vector2f(-34, -32 - TEXT_PADDING_VERT));
	onTextChanged(); // wrap point probably changed
}

void TextEditComponent::setValue(const std::string& val)
{
	mText = val;
	onTextChanged();
}

std::string TextEditComponent::getValue() const
{
	return mText;
}

std::string TextEditComponent::getAccessibilityText() const
{
	if (mPrivateText)
		return _("PROTECTED TEXT FIELD");
	if (mText.empty())
		return _("EMPTY TEXT FIELD");
	return std::string(_("TEXT FIELD")) + ". " + mText;
}

static int characterCount(const std::string& text, size_t end = std::string::npos)
{
	return std::count_if(text.begin(), text.begin() + std::min(end, text.size()),
		[](unsigned char value) { return (value & 0xC0) != 0x80; });
}

void TextEditComponent::announceProtectedValue(const std::string& value, bool expand)
{
	const auto reader = TextToSpeech::getInstance();
	if (!reader->isEnabled())
		return;
	if (value.empty())
		reader->say(_("EMPTY TEXT FIELD"), expand);
	else if (!Settings::getInstance()->getBool("TTSEchoPasswords"))
	{
		const int count = characterCount(value);
		reader->say(Utils::String::format(ngettext("%d asterisk", "%d asterisks", count), count), expand);
	}
	else
	{
		for (size_t cursor = 0; cursor < value.size();)
		{
			reader->sayCharacter(Utils::String::chars2Unicode(value, cursor), expand, true);
			expand = true;
		}
	}
}

std::string TextEditComponent::maskProtectedValue(const std::string& value, size_t end)
{
	return std::string(characterCount(value, end), '*');
}

std::string TextEditComponent::displayText(size_t end) const
{
	return mPrivateText ? maskProtectedValue(mText, end) : mText.substr(0, end);
}

void TextEditComponent::announceText(const std::string& context, bool expand) const
{
	const auto reader = TextToSpeech::getInstance();
	if (!reader->isEnabled())
		return;

	const auto field = getAccessibilityText();
	reader->say(context.empty() ? field : context + ". " + field, expand);
	if (mPrivateText)
		announceProtectedValue(mText, true);
}

bool TextEditComponent::canEchoText() const
{
	return !mPrivateText || Settings::getInstance()->getBool("TTSEchoPasswords");
}

#if defined(_ENABLE_TTS_) && !defined(WIN32)
static bool isWordSeparator(unsigned int character)
{
	return std::iswspace(character) ||
		(std::iswpunct(character) && character != '\'' && character != 0x2019 && character != '-' && character != '_');
}
#endif

void TextEditComponent::echoInsertion(const std::string& inserted, size_t start, size_t end)
{
#if defined(_ENABLE_TTS_) && !defined(WIN32)
	auto reader = TextToSpeech::getInstance();
	if (!canEchoText() || !reader->isEnabled() || inserted.empty())
		return;

	const auto echo = Settings::getInstance()->getInt("TTSTypingEcho");
	const bool echoCharacters = echo == TextToSpeech::ECHO_CHARACTERS || echo == TextToSpeech::ECHO_BOTH;
	const bool echoWords = echo == TextToSpeech::ECHO_WORDS || echo == TextToSpeech::ECHO_BOTH;
	bool queuedCharacter = false;
	if (echoCharacters)
	{
		size_t next = 0;
		const auto character = Utils::String::chars2Unicode(inserted, next);
		if (next == inserted.size() || inserted == "\r\n")
		{
			reader->sayCharacter(character, false, mPrivateText);
			queuedCharacter = true;
		}
		else
		{
			// Paste and IME can commit several characters at once.
			if (mPrivateText)
				announceProtectedValue(inserted, false);
			else
				reader->say(inserted);
			return;
		}
	}

	if (echoWords)
	{
		size_t wordStart = start;
		while (wordStart > 0)
		{
			auto previous = Utils::String::prevCursor(mText, wordStart);
			auto next = previous;
			if (isWordSeparator(Utils::String::chars2Unicode(mText, next)))
				break;
			wordStart = previous;
		}

		size_t lastWordEnd = wordStart;
		auto cursor = start;
		while (cursor < end)
		{
			const auto position = cursor;
			if (isWordSeparator(Utils::String::chars2Unicode(mText, cursor)))
				lastWordEnd = position;
		}
		if (lastWordEnd > wordStart)
			reader->say(mText.substr(wordStart, lastWordEnd - wordStart), queuedCharacter);
	}
#endif
}

void TextEditComponent::textInput(const char* text)
{
#if defined(_ENABLE_TTS_) && !defined(WIN32)
	const bool announceMaskChange = mEditing && text[0] && !canEchoText() &&
		TextToSpeech::getInstance()->isEnabled() && Settings::getInstance()->getInt("TTSTypingEcho") != TextToSpeech::ECHO_NONE;
	const int previousCount = announceMaskChange ? characterCount(mText) : 0;
#endif
	if (mEditing && text[0])
	{
		mCursorRepeatDir = 0;
		if (text[0] == '\b')
		{
			if (mCursor > 0)
			{
				size_t newCursor = Utils::String::prevCursor(mText, mCursor);
#if defined(_ENABLE_TTS_) && !defined(WIN32)
				const auto echo = Settings::getInstance()->getInt("TTSTypingEcho");
				if (canEchoText() && (echo == TextToSpeech::ECHO_CHARACTERS || echo == TextToSpeech::ECHO_BOTH))
				{
					auto next = newCursor;
					TextToSpeech::getInstance()->sayCharacter(Utils::String::chars2Unicode(mText, next), false, mPrivateText);
				}
#endif
				mText.erase(mText.begin() + newCursor, mText.begin() + mCursor);
				mCursor = (unsigned int)newCursor;
			}
		}
		else
		{
			const std::string inserted(text);
			const auto start = mCursor;
			if (start > 2 && Utils::String::nextCursor(inserted, 0) == inserted.size()
				&& Utils::String::isKorean(text) && Utils::String::isKorean(mText.substr(start - 3, 3).c_str()))
			{
				Utils::String::koreanTextInput(text, mText, mCursor);
				echoInsertion(inserted, mCursor, mCursor);
			}
			else
			{
				mText.insert(start, inserted);
				mCursor += inserted.size();
				echoInsertion(inserted, start, mCursor);
			}
		}
	}

#if defined(_ENABLE_TTS_) && !defined(WIN32)
	if (announceMaskChange && characterCount(mText) != previousCount)
		announceProtectedValue(mText, false);
#endif
	onTextChanged();
	onCursorChanged();
}

bool TextEditComponent::hasAnyKeyPressed()
{
	bool anyKeyPressed = false;

	int numKeys;
	const Uint8* keys = SDL_GetKeyboardState(&numKeys);
	for (int i = 0; i < numKeys && !anyKeyPressed; i++)
		anyKeyPressed |= keys[i];

	return anyKeyPressed;
}

void TextEditComponent::startEditing()
{
	if (mEditing)
		return;
	
	if (hasAnyKeyPressed())
	{
		// Defer if a key is pressed to avoid repeat behaviour if a TextEditComponent is opened with a keypress
		mDeferTextInputStart = true;
	}
	else
	{
		mDeferTextInputStart = false;
		SDL_StartTextInput();
	}

	mEditing = true;
	updateHelpPrompts();
}

void TextEditComponent::stopEditing()
{
	if (!mEditing)
		return;

	SDL_StopTextInput();
	mEditing = false;
	mDeferTextInputStart = false;
	updateHelpPrompts();
}

bool TextEditComponent::input(InputConfig* config, Input input)
{	
	bool const cursor_left = (config->getDeviceId() != DEVICE_KEYBOARD && config->isMappedLike("left", input)) ||
		(config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_LEFT);
	bool const cursor_right = (config->getDeviceId() != DEVICE_KEYBOARD && config->isMappedLike("right", input)) ||
		(config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_RIGHT);

	if(input.value == 0)
	{
		if(cursor_left || cursor_right)
			mCursorRepeatDir = 0;

		return false;
	}

	bool const cursor_up = (config->getDeviceId() != DEVICE_KEYBOARD && config->isMappedLike("up", input)) ||
		(config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_UP);
	bool const cursor_down = (config->getDeviceId() != DEVICE_KEYBOARD && config->isMappedLike("down", input)) ||
		(config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_DOWN);

	if (cursor_up || cursor_down)
	{
		if (mEditing)
			stopEditing();

		return false;
	}

	if((config->isMappedTo(BUTTON_OK, input) || (config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_RETURN)) && mFocused && !mEditing)
	{
		startEditing();
		return true;
	}

	if(mEditing)
	{
		if(config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_RETURN)
		{
			if(isMultiline())
			{
				textInput("\n");
			}
			else
			{
				stopEditing();
				return false;
			}

			return true;
		}

		if((config->getDeviceId() == DEVICE_KEYBOARD && input.id == SDLK_ESCAPE)) // || (config->getDeviceId() != DEVICE_KEYBOARD && config->isMappedTo(BUTTON_BACK, input)))
		{
			stopEditing();
			return false;
		}

		if(cursor_left || cursor_right)
		{
			mBlinkTime = 0;
			mCursorRepeatDir = cursor_left ? -1 : 1;
			mCursorRepeatTimer = -(CURSOR_REPEAT_START_DELAY - CURSOR_REPEAT_SPEED);
			moveCursor(mCursorRepeatDir);
			return true;
		} 
		else if(config->getDeviceId() == DEVICE_KEYBOARD)
		{
			switch(input.id)
			{
				case SDLK_HOME:
					setCursor(0);
					return true;

				case SDLK_END:
					setCursor(std::string::npos);
					return true;

				case SDLK_DELETE:
					if(mCursor < mText.length())
					{
						// Fake as Backspace one char to the right
						setCursor(Utils::String::nextCursor(mText, mCursor));
						textInput("\b");
					}
					return true;
			}

			// All input on keyboard
			return true;
		}
	}

	return false;
}

void TextEditComponent::update(int deltaTime)
{
	if (mEditing && mDeferTextInputStart)
	{
		if (!hasAnyKeyPressed())
		{
			SDL_StartTextInput();
			mDeferTextInputStart = false;
		}
	}

	mBlinkTime += deltaTime;
	if (mBlinkTime >= BLINKTIME)
		mBlinkTime = 0;

	updateCursorRepeat(deltaTime);
	GuiComponent::update(deltaTime);
}

void TextEditComponent::updateCursorRepeat(int deltaTime)
{
	if(mCursorRepeatDir == 0)
		return;

	mCursorRepeatTimer += deltaTime;
	while(mCursorRepeatTimer >= CURSOR_REPEAT_SPEED)
	{
		moveCursor(mCursorRepeatDir);
		mCursorRepeatTimer -= CURSOR_REPEAT_SPEED;
	}
}

void TextEditComponent::moveCursor(int amt)
{
	const auto previous = mCursor;
	mCursor = (unsigned int)Utils::String::moveCursor(mText, mCursor, amt);
	if (canEchoText() && previous != mCursor)
	{
		size_t next = std::min(previous, mCursor);
		TextToSpeech::getInstance()->sayCharacter(Utils::String::chars2Unicode(mText, next), false, mPrivateText);
	}
	onCursorChanged();
}

void TextEditComponent::setCursor(size_t pos)
{
	if(pos == std::string::npos)
		mCursor = (unsigned int)mText.length();
	else
		mCursor = (int)pos;

	moveCursor(0);
}

void TextEditComponent::onTextChanged()
{
	const auto text = displayText();
	std::string wrappedText = isMultiline() ? mFont->wrapText(text, getTextAreaSize().x()) : text;
	mTextCache = std::unique_ptr<TextCache>(mFont->buildTextCache(wrappedText, 0, 0, (ThemeData::getMenuTheme()->Text.color & 0xFFFFFF00) | getOpacity()));
	
	if(mCursor > (int)mText.length())
		mCursor = (unsigned int)mText.length();
}

void TextEditComponent::onCursorChanged()
{
	if(isMultiline())
	{
		const auto cursor = mPrivateText ? characterCount(mText, mCursor) : mCursor;
		Vector2f textSize = mFont->getWrappedTextCursorOffset(displayText(), getTextAreaSize().x(), cursor);

		if(mScrollOffset.y() + getTextAreaSize().y() < textSize.y() + mFont->getHeight()) //need to scroll down?
		{
			mScrollOffset[1] = textSize.y() - getTextAreaSize().y() + mFont->getHeight();
		}else if(mScrollOffset.y() > textSize.y()) //need to scroll up?
		{
			mScrollOffset[1] = textSize.y();
		}
	}else{
		Vector2f cursorPos = mFont->sizeText(displayText(mCursor));

		if(mScrollOffset.x() + getTextAreaSize().x() < cursorPos.x())
		{
			mScrollOffset[0] = cursorPos.x() - getTextAreaSize().x();
		}else if(mScrollOffset.x() > cursorPos.x())
		{
			mScrollOffset[0] = cursorPos.x();
		}
	}
}

void TextEditComponent::render(const Transform4x4f& parentTrans)
{
	Transform4x4f trans = getTransform() * parentTrans;

	auto rect = Renderer::getScreenRect(trans, mSize);
	if (!Renderer::isVisibleOnScreen(rect))
		return;

	renderChildren(trans);

	// text + cursor rendering
	// offset into our "text area" (padding)
	trans.translation() += Vector3f(getTextAreaPos().x(), getTextAreaPos().y(), 0);

	Vector2i clipPos((int)trans.translation().x(), (int)trans.translation().y());
	Vector3f dimScaled = trans * Vector3f(getTextAreaSize().x(), getTextAreaSize().y(), 0); // use "text area" size for clipping
	Vector2i clipDim((int)(dimScaled.x() - trans.translation().x()), (int)(dimScaled.y() - trans.translation().y()));
	Renderer::pushClipRect(clipPos, clipDim);

	trans.translate(Vector3f(-mScrollOffset.x(), -mScrollOffset.y(), 0));
	Renderer::setMatrix(trans);

	if(mTextCache)
	{
		mFont->renderTextCache(mTextCache.get());
	}

	// pop the clip early to allow the cursor to be drawn outside of the "text area"
	Renderer::popClipRect();

	// draw cursor
	//if(mEditing)
	{
		Vector2f cursorPos;
		if(isMultiline())
		{
			const auto cursor = mPrivateText ? characterCount(mText, mCursor) : mCursor;
			cursorPos = mFont->getWrappedTextCursorOffset(displayText(), getTextAreaSize().x(), cursor);
		}
		else
		{
			cursorPos = mFont->sizeText(displayText(mCursor));
			cursorPos[1] = 0;
		}

		if (!mEditing || mBlinkTime < BLINKTIME / 2 || mCursorRepeatDir != 0)
		{
			float cursorHeight = mFont->getHeight() * 0.8f;

			auto cursorColor = (ThemeData::getMenuTheme()->Text.color & 0xFFFFFF00) | getOpacity();
			if (!mEditing)
				cursorColor = (ThemeData::getMenuTheme()->Text.color & 0xFFFFFF00) | (unsigned char) (getOpacity() * 0.25f);

			Renderer::drawRect(cursorPos.x(), cursorPos.y() + (mFont->getHeight() - cursorHeight) / 2, 2.0f, cursorHeight, cursorColor, cursorColor); // 0x000000FF
		}
	}
}

bool TextEditComponent::isMultiline()
{
	return (getSize().y() > mFont->getHeight() * 1.25f);
}

Vector2f TextEditComponent::getTextAreaPos() const
{
	return Vector2f(TEXT_PADDING_HORIZ / 2.0f, TEXT_PADDING_VERT / 2.0f);
}

Vector2f TextEditComponent::getTextAreaSize() const
{
	return Vector2f(mSize.x() - TEXT_PADDING_HORIZ, mSize.y() - TEXT_PADDING_VERT);
}

std::vector<HelpPrompt> TextEditComponent::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts;
	
	if(mEditing)
		prompts.push_back(HelpPrompt("up/down/left/right", _("MOVE CURSOR")));
	else
		prompts.push_back(HelpPrompt(BUTTON_OK, _("EDIT")));
	
	return prompts;
}
