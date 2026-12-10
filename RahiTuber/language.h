#ifndef __LANGUAGE_H__
#define __LANGUAGE_H__

#include <unordered_map>
#include <memory>
#include <list>
#include <string>
#include <vector>

class LangInstance
{
public:
	static std::unordered_map<std::string, std::pair<bool, std::string>>& Get();
};

const std::string LangStr(const std::string& key, bool addKey = false);
#define LangCStr(...) LangStr(__VA_ARGS__).c_str()

void SetLangStr(const std::string& key, const std::string& str);

void ResetLangFreshness();

std::vector<std::pair<std::string, std::string>> GetExpired();

const std::unordered_map<std::string, std::pair<bool, std::string>>& GetLangMap();

void InitLangEN();

#endif
