#include "xmlConfig.h"

#include "defines.h"
#include "language.h"

using namespace tinyxml2;

xmlConfigLoader::xmlConfigLoader(AppConfig* appConfig, UIConfig* uiConfig, AudioConfig* audioConfig, const std::string& settingsXMLFile) :
	_appConfig(appConfig),
	_audioConfig(audioConfig),
	_uiConfig(uiConfig),
	_settingsFileName(settingsXMLFile),
	_errorMessage("")
{
}


xmlConfigLoader::~xmlConfigLoader()
{
}

bool xmlConfigLoader::loadCommon()
{
	_errorMessage = "";
	tinyxml2::XMLDocument doc;

	doc.LoadFile(_settingsFileName.c_str());

	if (doc.Error())
	{
		if (doc.ErrorID() == XML_ERROR_FILE_NOT_FOUND)
		{
			saveCommon();
			return true;
		}
		else
		{
			_errorMessage = "Failed to open document: " + _settingsFileName;
			return false;
		}
	}

	auto root = doc.FirstChildElement("Config");
	if (!root)
	{
		_errorMessage = "Could not find config element \"Config\": " + _settingsFileName;
		return false;
	}

	auto common = root->FirstChildElement("Common");
	if (!common)
	{
		_errorMessage = "Could not find config element \"Common\": " + _settingsFileName;
		return false;
	}

	common->QueryBoolAttribute("startMaximised", &_appConfig->_startMaximised);
	common->QueryFloatAttribute("lastWidth", &_appConfig->_minScrW);
	common->QueryFloatAttribute("lastHeight", &_appConfig->_minScrH);
	common->QueryIntAttribute("lastX", &_appConfig->_scrX);
	common->QueryIntAttribute("lastY", &_appConfig->_scrY);

	common->QueryFloatAttribute("uiScale", &_appConfig->customScaling);
	common->QueryIntAttribute("uiType", (int*)&_uiConfig->_layersUIType);
	common->QueryAttribute("followMonitorScale", &_appConfig->followMonitorScaling);

	_appConfig->_lastMenuPopPosition = { _appConfig->_scrX,_appConfig->_scrY };
	common->QueryBoolAttribute("menuPopped", &_appConfig->_menuPopPending);
	common->QueryIntAttribute("lastMenuX", &_appConfig->_lastMenuPopPosition.x);
	common->QueryIntAttribute("lastMenuY", &_appConfig->_lastMenuPopPosition.y);
		
	common->QueryBoolAttribute("alwaysOnTop", &_appConfig->_alwaysOnTop);
	common->QueryIntAttribute("lastAudioDevice", &_audioConfig->_devIdx);
	const char* lastDevName = common->Attribute("lastAudioDeviceName");
	if (lastDevName != NULL)
		_audioConfig->_lastDeviceName = lastDevName;
	common->QueryBoolAttribute("useKeyboardHook", &_appConfig->_useKeyboardHooks);
	common->QueryBoolAttribute("audioExpanded", &_uiConfig->_audioExpanded);
	common->QueryBoolAttribute("showBounds", &_uiConfig->_showLayerBounds);
	common->QueryBoolAttribute("highlightHovered", &_uiConfig->_hilightHovered);
	common->QueryBoolAttribute("compositeBackground", &_appConfig->_compositeOntoBackground);
	common->QueryBoolAttribute("alphaPremultiplied", &_appConfig->_alphaPremultiplied);
	common->QueryAttribute("alphaCutoff", &_appConfig->_alphaClip);
	common->QueryAttribute("hardEdges", &_appConfig->_sharpEdge);
	common->QueryAttribute("FXAA", &_appConfig->_FXAA);

	common->QueryBoolAttribute("useSpout2", &_appConfig->_useSpout2Sender);
	common->QueryBoolAttribute("nameWindowsSeperately", &_appConfig->_nameWindowWithSet);

	common->QueryBoolAttribute("createMinimal", &_appConfig->_createMinimalLayers);
	common->QueryIntAttribute("numberEditType", &_uiConfig->_numberEditType);
	UpdateToolTipHint(_uiConfig->_numbertooltips[_uiConfig->_numberEditType].c_str());

	common->QueryBoolAttribute("trackMouse", &_appConfig->_mouseTrackingEnabled);
	common->QueryBoolAttribute("trackController", &_appConfig->_controllerTrackingEnabled);

	common->QueryBoolAttribute("unloadTimeoutEnabled", &_appConfig->_unloadTimeoutEnabled);
	common->QueryIntAttribute("unloadTimeout", &_appConfig->_unloadTimeoutSetting);

	if (_appConfig->_unloadTimeoutEnabled)
		_appConfig->_unloadTimeout = _appConfig->_unloadTimeoutSetting;

	common->QueryBoolAttribute("checkForUpdates", &_appConfig->_checkForUpdates);

	common->QueryBoolAttribute("listenHTTP", &_appConfig->_listenHTTP);
	common->QueryIntAttribute("httpPort", &_appConfig->_httpPort);

	int r = -1;
	int g = -1; 
	int b = -1;
	common->QueryIntAttribute("lastBgCol_r", &r);
	common->QueryIntAttribute("lastBgCol_g", &g);
	common->QueryIntAttribute("lastBgCol_b", &b);
	if (r >= 0 && g >= 0 && b >= 0)
	{
		_appConfig->_bgColor = sf::Color(r, g, b);
	}

	common->QueryAttribute("transparent", &_appConfig->_transparent);
	common->QueryAttribute("menuOnStart", &_uiConfig->_showMenuOnStart);
	const char* lastLayers = common->Attribute("lastLayerSet");
	if (lastLayers != NULL)
		_appConfig->_lastLayerSet = lastLayers;

	common->QueryAttribute("softFall", &_audioConfig->_smoothFactor);

	common->QueryAttribute("maxLevel", &_audioConfig->_fixedMax);
	common->QueryAttribute("softMax", &_audioConfig->_softMaximum);

	common->QueryAttribute("audioFilter", &_audioConfig->_doFiltering);

	common->QueryAttribute("compression", &_audioConfig->_compression);

	common->QueryBoolAttribute("vsync", &_appConfig->_enableVSync);
	common->QueryAttribute("fpsLimit", &_appConfig->_fpsLimit);

	common->QueryAttribute("gamepadAPI", &_appConfig->_gamepadAPI);
	common->QueryAttribute("gamepadThreaded", &_appConfig->_gamepadThreaded);

	common->QueryAttribute("mouseAPI", &_appConfig->_mouseAPI);
	common->QueryAttribute("mouseRelative", &_appConfig->_mouseRelative);
	common->QueryAttribute("mouseTimeout", &_appConfig->_mouseTimeout);
	common->QueryAttribute("mouseEase", &_appConfig->_mouseEase);
	common->QueryAttribute("mouseReturnSpeed", &_appConfig->_mouseReturnSpeed);
	common->QueryAttribute("mouseDeadzone", &_appConfig->_mouseDeadzone);
	common->QueryAttribute("mouseConstrain", &_appConfig->_mouseConstrain);

	common->QueryAttribute("acceptMergeDuplicates", &_appConfig->_layerManAcceptMergeDuplicates);
	common->QueryAttribute("savePortableRelativeToXML", &_appConfig->_savePortableRelativeToXML);

	const char* langFile = common->Attribute("languageFile");
	if (langFile)
		_uiConfig->_selectedLangFile = langFile;

	auto themeElmt = common->FirstChildElement("Theme");

	while(themeElmt)
	{
		const char* themeName = themeElmt->Attribute("name");
		if (themeName != NULL)
		{
			auto& theme = _uiConfig->_themes[themeName];

			themeElmt->QueryAttribute("main_r", &theme.first.x);
			themeElmt->QueryAttribute("main_g", &theme.first.y);
			themeElmt->QueryAttribute("main_b", &theme.first.z);
			themeElmt->QueryAttribute("accent_r", &theme.second.x);
			themeElmt->QueryAttribute("accent_g", &theme.second.y);
			themeElmt->QueryAttribute("accent_b", &theme.second.z);

			const char* fontPath = themeElmt->Attribute("font");
			if (fontPath != NULL)
				theme.fontName = fontPath;

			themeElmt->QueryAttribute("fontSize", &theme.fontSize);
		}

		themeElmt = themeElmt->NextSiblingElement("Theme");
	}

	const char* theme = common->Attribute("theme");
	if (theme != NULL && _uiConfig->_themes.count(theme) != 0)
		_uiConfig->_theme = theme;

	auto PhonemeCfg = common->FirstChildElement("PhonemeConfig");
	if (PhonemeCfg) {
		PhonemeCfg->QueryAttribute("subSplit", &_audioConfig->_subSplit);
		PhonemeCfg->QueryAttribute("bassSplit", &_audioConfig->_bassSplit);
		PhonemeCfg->QueryAttribute("midSplit", &_audioConfig->_midSplit);
		PhonemeCfg->QueryAttribute("trebleSplit", &_audioConfig->_trebleSplit);
		PhonemeCfg->QueryAttribute("peakPTolerance", &_audioConfig->peakPTolerance);
		PhonemeCfg->QueryAttribute("subPTolerance", &_audioConfig->subPTolerance);
		PhonemeCfg->QueryAttribute("midSTolerance", &_audioConfig->midSTolerance);
		PhonemeCfg->QueryAttribute("balanceWTolerance", &_audioConfig->balanceWTolerance);
		PhonemeCfg->QueryAttribute("balanceETolerance", &_audioConfig->balanceETolerance);
		PhonemeCfg->QueryAttribute("AConfidenceBoost", &_audioConfig->AConfidenceBoost);
		PhonemeCfg->QueryAttribute("EConfidenceBoost", &_audioConfig->EConfidenceBoost);
		PhonemeCfg->QueryAttribute("SConfidenceBoost", &_audioConfig->SConfidenceBoost);
		PhonemeCfg->QueryAttribute("PConfidenceBoost", &_audioConfig->PConfidenceBoost);
		PhonemeCfg->QueryAttribute("WConfidenceBoost", &_audioConfig->WConfidenceBoost);
	}

	auto ShortcutCfg = common->FirstChildElement("Shortcuts");
	if (ShortcutCfg) {
		ShortcutCfg->QueryAttribute("PushToTalkEnabled", &_appConfig->_pushToTalkEnabled);
		ShortcutCfg->QueryAttribute("PTTScancode", (int*)&_appConfig->_pttKey);
	}


	return true;
}

bool xmlConfigLoader::saveCommon()
{
	_errorMessage = "";
	tinyxml2::XMLDocument doc;

	doc.LoadFile(_settingsFileName.c_str());

	auto root = doc.FirstChildElement("Config");
	if (!root) root = doc.InsertFirstChild(doc.NewElement("Config"))->ToElement();
	if (root)
	{
		auto common = root->FirstChildElement("Common");
		if (!common) common = doc.NewElement("Common");
		common = root->InsertFirstChild(common)->ToElement();
		if (common)
		{
			common->SetAttribute("startMaximised", _appConfig->_startMaximised);
			common->SetAttribute("lastWidth", _appConfig->_minScrW);
			common->SetAttribute("lastHeight", _appConfig->_minScrH);
			common->SetAttribute("lastX", _appConfig->_scrX);
			common->SetAttribute("lastY", _appConfig->_scrY);

			common->SetAttribute("uiScale", _appConfig->customScaling);
			common->SetAttribute("uiType", (int)_uiConfig->_layersUIType);
			common->SetAttribute("followMonitorScale", _appConfig->followMonitorScaling);

			common->SetAttribute("menuPopped", _appConfig->_menuPopped);
			common->SetAttribute("lastMenuX", (int)_appConfig->_lastMenuPopPosition.x);
			common->SetAttribute("lastMenuY", (int)_appConfig->_lastMenuPopPosition.y);

			common->SetAttribute("alwaysOnTop", _appConfig->_alwaysOnTop);
			common->SetAttribute("lastAudioDevice", _audioConfig->_devIdx);
			common->SetAttribute("lastAudioDeviceName", _audioConfig->_lastDeviceName.c_str());
			common->SetAttribute("useKeyboardHook", _appConfig->_useKeyboardHooks);
			common->SetAttribute("audioExpanded", _uiConfig->_audioExpanded);
			common->SetAttribute("showBounds", _uiConfig->_showLayerBounds);
			common->SetAttribute("highlightHovered", _uiConfig->_hilightHovered);
			common->SetAttribute("compositeBackground", _appConfig->_compositeOntoBackground);
			common->SetAttribute("alphaPremultiplied", _appConfig->_alphaPremultiplied);
			common->SetAttribute("alphaCutoff", _appConfig->_alphaClip);
			common->SetAttribute("hardEdges", _appConfig->_sharpEdge);
			common->SetAttribute("FXAA", _appConfig->_FXAA);

			common->SetAttribute("useSpout2", _appConfig->_useSpout2Sender);
			common->SetAttribute("nameWindowsSeperately", _appConfig->_nameWindowWithSet);

			common->SetAttribute("createMinimal", _appConfig->_createMinimalLayers);
			common->SetAttribute("numberEditType", _uiConfig->_numberEditType);

			common->SetAttribute("unloadTimeoutEnabled", _appConfig->_unloadTimeoutEnabled);
			common->SetAttribute("unloadTimeout", _appConfig->_unloadTimeoutSetting);

			common->SetAttribute("trackMouse", _appConfig->_mouseTrackingEnabled);
			common->SetAttribute("trackController", _appConfig->_controllerTrackingEnabled);

			common->SetAttribute("checkForUpdates", _appConfig->_checkForUpdates);

			common->SetAttribute("listenHTTP", _appConfig->_listenHTTP);
			common->SetAttribute("httpPort", _appConfig->_httpPort);

			common->SetAttribute("lastBgCol_r", _appConfig->_bgColor.r);
			common->SetAttribute("lastBgCol_g", _appConfig->_bgColor.g);
			common->SetAttribute("lastBgCol_b", _appConfig->_bgColor.b);

			common->SetAttribute("transparent", _appConfig->_transparent);
			common->SetAttribute("menuOnStart", _uiConfig->_showMenuOnStart);
			common->SetAttribute("lastLayerSet", _appConfig->_lastLayerSet.c_str());
			common->SetAttribute("softFall", _audioConfig->_smoothFactor);

			common->SetAttribute("maxLevel", _audioConfig->_fixedMax);
			common->SetAttribute("softMax", _audioConfig->_softMaximum);

			common->SetAttribute("audioFilter", _audioConfig->_doFiltering);

			common->SetAttribute("compression", _audioConfig->_compression);

			common->SetAttribute("theme", _uiConfig->_theme.c_str());

			common->SetAttribute("vsync", _appConfig->_enableVSync);
			common->SetAttribute("fpsLimit", _appConfig->_fpsLimit);

			common->SetAttribute("gamepadAPI", _appConfig->_gamepadAPI);

			bool threadSafe = true;
#ifdef _WIN32
			threadSafe = _appConfig->_mouseAPI != GamepadAPI::GAMEPAD_API_RAWINPUT;
#endif
			common->SetAttribute("gamepadThreaded", threadSafe ? _appConfig->_gamepadThreaded  : false);

			common->SetAttribute("mouseAPI", _appConfig->_mouseAPI);
			common->SetAttribute("mouseRelative", _appConfig->_mouseRelative);
			common->SetAttribute("mouseTimeout", _appConfig->_mouseTimeout);
			common->SetAttribute("mouseEase", _appConfig->_mouseEase);
			common->SetAttribute("mouseReturnSpeed", _appConfig->_mouseReturnSpeed);
			common->SetAttribute("mouseDeadzone", _appConfig->_mouseDeadzone);
			common->SetAttribute("mouseConstrain", _appConfig->_mouseConstrain);

			common->SetAttribute("acceptMergeDuplicates", _appConfig->_layerManAcceptMergeDuplicates);
			common->SetAttribute("savePortableRelativeToXML", _appConfig->_savePortableRelativeToXML);

			common->SetAttribute("languageFile", _uiConfig->_selectedLangFile.c_str());

			auto themeElmt = common->FirstChildElement("Theme");

			while (themeElmt)
			{
				common->DeleteChild(themeElmt);
				themeElmt = common->FirstChildElement("Theme");
			}

			for (auto& theme : _uiConfig->_themes)
			{
				auto themeElmt = common->InsertEndChild(doc.NewElement("Theme"))->ToElement();
				themeElmt->SetAttribute("name", theme.first.c_str());
				themeElmt->SetAttribute("main_r", theme.second.first.x);
				themeElmt->SetAttribute("main_g", theme.second.first.y);
				themeElmt->SetAttribute("main_b", theme.second.first.z);
				themeElmt->SetAttribute("accent_r", theme.second.second.x);
				themeElmt->SetAttribute("accent_g", theme.second.second.y);
				themeElmt->SetAttribute("accent_b", theme.second.second.z);
				themeElmt->SetAttribute("font", theme.second.fontName.c_str());
				themeElmt->SetAttribute("fontSize", theme.second.fontSize);
			}


			auto PhonemeCfg = common->FirstChildElement("PhonemeConfig");
			if (!PhonemeCfg) PhonemeCfg = common->InsertNewChildElement("PhonemeConfig");
			PhonemeCfg->SetAttribute("subSplit", _audioConfig->_subSplit);
			PhonemeCfg->SetAttribute("bassSplit", _audioConfig->_bassSplit);
			PhonemeCfg->SetAttribute("midSplit", _audioConfig->_midSplit);
			PhonemeCfg->SetAttribute("trebleSplit", _audioConfig->_trebleSplit);

			PhonemeCfg->SetAttribute("peakPTolerance", _audioConfig->peakPTolerance);
			PhonemeCfg->SetAttribute("subPTolerance", _audioConfig->subPTolerance);
			PhonemeCfg->SetAttribute("midSTolerance", _audioConfig->midSTolerance);
			PhonemeCfg->SetAttribute("balanceWTolerance", _audioConfig->balanceWTolerance);
			PhonemeCfg->SetAttribute("balanceETolerance", _audioConfig->balanceETolerance);

			PhonemeCfg->SetAttribute("AConfidenceBoost", _audioConfig->AConfidenceBoost);
			PhonemeCfg->SetAttribute("EConfidenceBoost", _audioConfig->EConfidenceBoost);
			PhonemeCfg->SetAttribute("SConfidenceBoost", _audioConfig->SConfidenceBoost);
			PhonemeCfg->SetAttribute("PConfidenceBoost", _audioConfig->PConfidenceBoost);
			PhonemeCfg->SetAttribute("WConfidenceBoost", _audioConfig->WConfidenceBoost);


			auto ShortcutCfg = common->FirstChildElement("Shortcuts");
			if (!ShortcutCfg) ShortcutCfg = common->InsertNewChildElement("Shortcuts");

			ShortcutCfg->SetAttribute("PushToTalkEnabled", _appConfig->_pushToTalkEnabled);
			ShortcutCfg->SetAttribute("PTTScancode", (int)_appConfig->_pttKey);

		}
	}
	else return false;
	
	doc.SaveFile(_settingsFileName.c_str());

	if (doc.Error())
	{
		_errorMessage = "Failed to save document: " + _settingsFileName;
		return false;
	}

	return true;
}

bool xmlConfigLoader::loadPresetNames()
{
	tinyxml2::XMLDocument doc;

	_uiConfig->_presetNames.clear();

	doc.LoadFile(_settingsFileName.c_str());

	auto root = doc.FirstChildElement("Config");
	if (!root) return false;

	auto presets = root->FirstChildElement("Presets");
	if (!presets) return false;

	auto preset = presets->FirstChildElement("Preset");
	while (preset)
	{
		_uiConfig->_presetNames.push_back(preset->Attribute("Name"));
		preset = preset->NextSiblingElement("Preset");
	}
	
	return true;
}

bool xmlConfigLoader::loadPreset(const std::string & presetName)
{
	tinyxml2::XMLDocument doc;
	doc.LoadFile(_settingsFileName.c_str());

	auto root = doc.FirstChildElement("Config");
	if (!root) root = doc.InsertFirstChild(doc.NewElement("Config"))->ToElement();
	if (!root) return false;

	auto presets = root->FirstChildElement("Presets");
	if (!presets) presets = root->InsertEndChild(doc.NewElement("Presets"))->ToElement();
	if (!presets) return false;

	auto preset = presets->FirstChildElement("Preset");

	//Check to see if a preset with this name exists already
	while (preset)
	{
		if (preset->Attribute("Name") == presetName)
		{
			break;
		}
		preset = preset->NextSiblingElement("Preset");
	}

	if (!preset)
	{
		//preset doesn't exist
		return false;
	}

	preset->QueryBoolAttribute("AffectsWindow", &_uiConfig->_saveWindowInfo);

	if (_uiConfig->_saveWindowInfo)
	{
		auto window = preset->FirstChildElement("Window");
		if (window)
		{
			window->QueryIntAttribute("x", &_appConfig->_scrX);
			window->QueryIntAttribute("y", &_appConfig->_scrY);
			window->QueryFloatAttribute("w", &_appConfig->_minScrW);
			window->QueryFloatAttribute("h", &_appConfig->_minScrH);
			window->QueryBoolAttribute("AlwaysOnTop", &_appConfig->_alwaysOnTop);
			window->QueryBoolAttribute("Transparent", &_appConfig->_transparent);
			window->QueryFloatAttribute("MinOpacity", &_appConfig->_minOpacity);

			int r = -1;
			int g = -1;
			int b = -1;
			window->QueryIntAttribute("bgCol_r", &r);
			window->QueryIntAttribute("bgCol_g", &g);
			window->QueryIntAttribute("bgCol_b", &b);
			if (r >= 0 && g >= 0 && b >= 0)
			{
				_appConfig->_bgColor = sf::Color(r, g, b);
			}

			_uiConfig->_windowSettingsChanged = true;
		}
	}

	return true;
}

bool xmlConfigLoader::savePreset(const std::string & presetName)
{
	tinyxml2::XMLDocument doc;
	doc.LoadFile(_settingsFileName.c_str());

	auto root = doc.FirstChildElement("Config");
	if (!root) root = doc.InsertFirstChild(doc.NewElement("Config"))->ToElement();
	if (!root) return false;

	auto presets = root->FirstChildElement("Presets");
	if (!presets) presets = root->InsertEndChild(doc.NewElement("Presets"))->ToElement();
	if (!presets) return false;

	auto preset = presets->FirstChildElement("Preset");

	//Check to see if a preset with this name exists already
	while (preset)
	{
		if (preset->Attribute("Name") == presetName)
		{
			break;
		}
		preset = preset->NextSiblingElement("Preset");
	}

	if (!preset)
	{
		preset = presets->InsertEndChild(doc.NewElement("Preset"))->ToElement();
	}

	
	preset->SetAttribute("Name", presetName.c_str());
	preset->SetAttribute("AffectsWindow", _uiConfig->_saveWindowInfo);

	if (_uiConfig->_saveWindowInfo)
	{
		auto window = preset->FirstChildElement("Window");
		if (!window) window = preset->InsertEndChild(doc.NewElement("Window"))->ToElement();

		window->SetAttribute("x", _appConfig->_scrX);
		window->SetAttribute("y", _appConfig->_scrY);
		window->SetAttribute("w", _appConfig->_minScrW);
		window->SetAttribute("h", _appConfig->_minScrH);
		window->SetAttribute("AlwaysOnTop", _appConfig->_alwaysOnTop);
		window->SetAttribute("Transparent", _appConfig->_transparent);
		window->SetAttribute("MinOpacity", _appConfig->_minOpacity);
		window->SetAttribute("bgCol_r", _appConfig->_bgColor.r);
		window->SetAttribute("bgCol_g", _appConfig->_bgColor.g);
		window->SetAttribute("bgCol_b", _appConfig->_bgColor.b);
	}

	doc.SaveFile(_settingsFileName.c_str());

	return true;
}

bool xmlConfigLoader::saveLangFile()
{
	_errorMessage = "";
	tinyxml2::XMLDocument doc;

	fs::create_directories(_appConfig->_appLocation + "/lang/");
	std::string langFileEng = (_appConfig->_appLocation + "/lang/english.xml");
	doc.LoadFile(langFileEng.c_str());

	auto root = doc.FirstChildElement("Language");
	if (!root) root = doc.InsertFirstChild(doc.NewElement("Language"))->ToElement();
	if (root)
	{
		root->SetAttribute("Name", "English");

		auto langStrings = GetLangMap();

		for (auto& pair : langStrings)
		{
			const std::string& key = pair.first;
			const std::string& text = pair.second.second;

			size_t pointPos = key.find('.');
			std::string category = key.substr(0, pointPos);
			std::string name = key.substr(pointPos+1);

			auto elm = root->FirstChildElement(category.c_str());
			if (!elm)
				elm = root->InsertNewChildElement(category.c_str());

			auto item = elm->FirstChildElement(name.c_str());
			if (!item)
				item = elm->InsertNewChildElement(name.c_str());

			item->SetText(text.c_str());

		}
		
	}

	doc.SaveFile(langFileEng.c_str());
	return true;
}

bool xmlConfigLoader::loadLangFile(const std::string& langFileName)
{
	_errorMessage = "";
	tinyxml2::XMLDocument doc;

	doc.LoadFile(langFileName.c_str());

	auto root = doc.FirstChildElement("Language");
	if (!root) 
	{
		return false;
	}
	else
	{
		const char* langName = root->Attribute("Name");
		if (langName == nullptr)
			langName = "Unknown";

		ResetLangFreshness();

		auto category = root->FirstChildElement();
		while (category)
		{
			auto item = category->FirstChildElement();
			while (item)
			{
				std::string catName = category->Name();
				std::string itemName = item->Name();

				std::string itemText = item->GetText();

				std::string key = catName + "." + itemName;

				SetLangStr(key, itemText);

				item = item->NextSiblingElement();
			}
			category = category->NextSiblingElement();
		}

		auto expired = GetExpired();
		if (expired.size() > 0)
		{
			auto expiredElm = doc.FirstChildElement("Untranslated"); 
			if(!expiredElm)
				expiredElm = doc.InsertFirstChild(doc.NewElement("Untranslated"))->ToElement();

			for (auto& pair : expired)
			{
				const std::string& key = pair.first;
				const std::string& text = pair.second;

				size_t pointPos = key.find('.');
				std::string category = key.substr(0, pointPos);
				std::string name = key.substr(pointPos + 1);

				auto elm = expiredElm->FirstChildElement(category.c_str());
				if (!elm)
					elm = expiredElm->InsertNewChildElement(category.c_str());

				auto item = elm->FirstChildElement(name.c_str());
				if (!item)
					item = elm->InsertNewChildElement(name.c_str());

				item->SetText(text.c_str());

			}

			doc.SaveFile(langFileName.c_str());
		}

	}

	return true;
}