#pragma once
#ifndef ES_CORE_HELP_PROMPT_H
#define ES_CORE_HELP_PROMPT_H

#include <string>
#include <functional>

struct HelpPrompt
{
	HelpPrompt() { }

	HelpPrompt(const std::string& button, const std::string& label, const std::function<void()>& onclick = nullptr,
		const std::string& spokenPress = {}, const std::string& spokenHold = {})
		: first(button), second(label), action(onclick), pressAction(spokenPress), holdAction(spokenHold) {}

	std::string first;
	std::string second;	
	
	std::function<void()> action;
	std::string pressAction;
	std::string holdAction;
};

//typedef std::pair<std::string, std::string> HelpPrompt;

#endif // ES_CORE_HELP_PROMPT_H
