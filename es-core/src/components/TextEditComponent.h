#pragma once
#ifndef ES_CORE_COMPONENTS_TEXT_EDIT_COMPONENT_H
#define ES_CORE_COMPONENTS_TEXT_EDIT_COMPONENT_H

#include "components/NinePatchComponent.h"
#include "GuiComponent.h"

class Font;
class TextCache;

// Used to enter text.
class TextEditComponent : public GuiComponent
{
public:
	TextEditComponent(Window* window, bool privateText = false);
	~TextEditComponent() override;
	
	void textInput(const char* text) override;
	bool input(InputConfig* config, Input input) override;
	void update(int deltaTime) override;
	void render(const Transform4x4f& parentTrans) override;

	void onFocusGained() override;
	void onFocusLost() override;

	void onSizeChanged() override;

	void setValue(const std::string& val) override;
	std::string getValue() const override;
	std::string getAccessibilityText() const override;
	void announceText(const std::string& context = {}, bool expand = false) const;
	static void announceProtectedValue(const std::string& value, bool expand);
	static std::string maskProtectedValue(const std::string& value, size_t end = std::string::npos);

	inline bool isEditing() const { return mEditing; };
	inline const std::shared_ptr<Font>& getFont() const { return mFont; }

	void setCursor(size_t pos);

	virtual std::vector<HelpPrompt> getHelpPrompts() override;

	void startEditing(); 
	void stopEditing(); 

private:
	bool hasAnyKeyPressed();

	void onTextChanged();
	void onCursorChanged();

	void updateCursorRepeat(int deltaTime);
	void moveCursor(int amt);
	void echoInsertion(const std::string& inserted, size_t start, size_t end);
	bool canEchoText() const;
	std::string displayText(size_t end = std::string::npos) const;

	bool isMultiline();
	Vector2f getTextAreaPos() const;
	Vector2f getTextAreaSize() const;

	std::string mText;
	bool mFocused;
	bool mEditing;
	unsigned int mCursor; // byte offset in the UTF-8 text

	int mCursorRepeatTimer;
	int mCursorRepeatDir;

	Vector2f mScrollOffset;

	NinePatchComponent mBox;

	std::shared_ptr<Font> mFont;
	std::unique_ptr<TextCache> mTextCache;

	int mBlinkTime;
	bool mDeferTextInputStart;
	const bool mPrivateText;
};

#endif // ES_CORE_COMPONENTS_TEXT_EDIT_COMPONENT_H
