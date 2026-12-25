#include "GuiComponent.h"

#include "components/NinePatchComponent.h"
#include "components/ButtonComponent.h"
#include "components/ComponentGrid.h"
#include "components/TextEditComponent.h"
#include "components/TextComponent.h"
#include <functional>

class GuiTextEditPopupKeyboard : public GuiComponent
{
public:
	GuiTextEditPopupKeyboard(Window* window, const std::string& title, const std::string& initValue,
		const std::function<void(const std::string&)>& okCallback, bool multiLine, const std::string acceptBtnText = "OK",
		bool privateText = false);

	bool input(InputConfig* config, Input input);
	void onShow() override;
	//void update(int deltatime) override;
	void onSizeChanged();
	std::vector<HelpPrompt> getHelpPrompts() override;

private:
	class KeyboardButton
	{
	public:
		std::shared_ptr<ButtonComponent> button;
		const std::string key;
		const std::string shiftedKey;
		const std::string altedKey;
		const std::string altedShiftedKey;
		KeyboardButton(const std::shared_ptr<ButtonComponent> b, const std::string& k, const std::string& sk, const std::string& ak, const std::string& ask) : button(b), key(k), shiftedKey(sk), altedKey(ak), altedShiftedKey(ask) {};
	};
	
	std::shared_ptr<ButtonComponent> makeButton(const std::string& key, const std::string& shiftedKey, const std::string& altedKey, const std::string& altedShiftedKey);
	std::vector<KeyboardButton> keyboardButtons;
	
	std::shared_ptr<ButtonComponent> mShiftButton;	
	std::shared_ptr<ButtonComponent> mAltButton;

	std::string spokenKey(const std::string& key) const;
	std::string keyboardMode() const;
	void announceKeyboardMode(bool expand = false);
	void setModifierStyle(const std::shared_ptr<ButtonComponent>& button, bool active);
	void updateKeyboardButtons();
	void shiftKeys(bool expand = false);
	void altKeys();

	NinePatchComponent mBackground;
	ComponentGrid mGrid;

	std::shared_ptr<TextComponent> mTitle;
	std::shared_ptr<TextEditComponent> mText;
	std::shared_ptr<ComponentGrid> mKeyboardGrid;
	
	std::function<void(const std::string&)> mOkCallback;
	const std::string mAcceptBtnText;

	bool mMultiLine;
	bool mKoreanLayout = false;
	bool mShift = false;	
	bool mAlt = false;
};

