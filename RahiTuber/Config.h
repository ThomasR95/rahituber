#pragma once

#include "portaudio.h"

#undef None // X11 causes compile to fail if we don't undef this
#include "SFML/Graphics.hpp"
#include "SFML/Main.hpp"
#include "SFML/System.hpp"

#include "ffwdClock.h"

#include <memory>
#include <deque>
#include <mutex>

#include "defines.h"

#include "language.h"

#include "TextureManager.h"

#include <fstream>
#include <thread>

#include "simple_fft/fft_settings.h"
#include "imgui-SFML.h"

#include "GamePad.h"


// typedefing vectors
typedef std::vector<real_type> RealArray1D;
typedef std::vector<complex_type> ComplexArray1D;
typedef std::vector<std::vector<real_type> > RealArray2D;
typedef std::vector<std::vector<complex_type> > ComplexArray2D;
typedef std::vector<std::vector<std::vector<real_type> > > RealArray3D;
typedef std::vector<std::vector<std::vector<complex_type> > > ComplexArray3D;

#define SCRW 1280
#define SCRH 720

/* PortAudio setup */
#define NUM_CHANNELS    (2)
#define FRAMES_PER_BUFFER  512
#define SAMPLE_RATE 44100

#define PA_SAMPLE_TYPE  paFloat32
typedef float SAMPLE;
#define SAMPLE_SILENCE (0.0f)
#define PRINTF_S_FORMAT "%.8f"

class xmlConfigLoader;
class WebSocket;

struct AppConfig
{
	xmlConfigLoader* _loader = nullptr;
	std::string lastLayerSettingsFile = "";
	std::string windowName = "RahiTuber";
	bool _pendingNameChange = false;
	bool _pendingSpoutNameChange = false;
	std::mutex _nameLock;
	bool _nameWindowWithSet = false;

	bool _listenHTTP = false;
	int _httpPort = 8000;
	WebSocket* _webSocket;

	bool _transparent = false;
	float _alphaClip = 0.001;
	bool _sharpEdge = true;
	bool _FXAA = true;

	sf::Color _bgColor = sf::Color(128,110,128);

	float _fullScrW = 1920;
	float _fullScrH = 1080;
	float _minScrW = SCRW;
	float _minScrH = SCRH;
	float _scrW = SCRW;
	float _scrH = SCRH;
	float _ratio = 16.f / 9.f;
	int _scrX = 0;
	int _scrY = 0;
	float scalingFactor = 1.0;
	float mainWindowScaling = 1.0;
	float menuWindowScaling = 1.0;
	float customScaling = 1.0;
	bool followMonitorScaling = true;

	bool _enableVSync = false;

	sf::RenderWindow _window;
	sf::RenderWindow _menuWindow;
	sf::RenderTexture _layersRT;
	sf::RenderTexture _menuRT;
	sf::RectangleShape _RTPlane;
	sf::RectangleShape _menuPlane;

	sf::Texture _captureTex;

	sf::Shader _shader;
	float _minOpacity = 0.25f;

	bool _startMaximised = false;
	bool _isFullScreen = false;
	bool _wasFullScreen = false;
	bool _alwaysOnTop = false;
	bool _useKeyboardHooks = false;
	bool _menuPopped = false;
	bool _menuPopPending = false;

	bool _pushToTalkEnabled = false;
	sf::Keyboard::Scan::Scancode _pttKey = sf::Keyboard::Scan::Scancode::RAlt;
	bool _pttActive = false;

	sf::Vector2i _lastMenuPopPosition = { 0, 0 };

	float _fps = 0;
	int _fpsLimit = 60;

	sf::Clock _timer;

	ffwdClock _hoverTimer;

	sf::Clock _runTime;

	std::string _lastLayerSet = u8"lastLayers";
	bool _layerManAcceptMergeDuplicates = false;
	bool _savePortableRelativeToXML = true;

	//debug audio bars
	std::vector<sf::RectangleShape> bars;
	sf::RectangleShape bar_subShrtAv;
	sf::RectangleShape bar_subLongAv;
	sf::RectangleShape bar_bassShrtAv;
	sf::RectangleShape bar_bassLongAv;
	sf::RectangleShape bar_midShrtAv;
	sf::RectangleShape bar_midLongAv;
	sf::RectangleShape bar_trebShrtAv;
	sf::RectangleShape bar_trebLongAv;

	TextureManager _textureMan;

	std::string _appLocation = u8"";

	std::string _logFileLocation = "";
	std::fstream _logStream = {};

	bool _useSpout2Sender = false;
	bool _spoutNeedsCPU = false;

	bool _createMinimalLayers = false;
	bool _undoRotationEffectFix = false;

	bool _mouseTrackingEnabled = true;
	bool _controllerTrackingEnabled = true;

	float _versionNumber = 0.0;
	bool _checkForUpdates = true;
	bool _updateAvailable = false;
	float _versionAvailable = 0.0;
	std::thread* _checkUpdateThread = nullptr;

	bool _compositeOntoBackground = true;
	bool _alphaPremultiplied = true;
	int _unloadTimeoutSetting = 10;
	int _unloadTimeout = 0;
	bool _unloadTimeoutEnabled = false;

	int _gamepadAPI = 0;
	int _gamepadModel = 0;
	bool _gamepadThreaded = false;

	int _mouseAPI = GamepadAPI::GAMEPAD_API_SFML;
	bool _mouseRelative = false;
	float _mouseTimeout = 0.5f;
	float _mouseEase = 0.5f;
	float _mouseReturnSpeed = 4000;
	float _mouseDeadzone = 2;
	bool _mouseConstrain = false;

	sf::Vector2f _globalMouseNeutral = {};
	sf::Vector2f _globalMouseBounds = {};
	bool _globalMouseNeutralFollows = false;

	bool _gpuCompatibility = false;
};

typedef struct
{

}
paTestData;

struct AudioConfig
{
	float _cutoff = 0.0006f;

	SAMPLE _overallLevel = 0.f;
	SAMPLE _overallSoftFall = 0.0001f;
	SAMPLE _runningMax = 0.0001f;
	SAMPLE _overallMax = 0.0001f;

	std::vector<SAMPLE> _frames;
	RealArray1D _fftData;
	ComplexArray1D _frequencyData;
	std::mutex _freqDataMutex;

	SAMPLE _subHi = 0.0f;
	SAMPLE _subMax = 0.0f;
	SAMPLE _subSoftFall = 0.0f;
	SAMPLE _subShortAverage = 0.0f;
	SAMPLE _subLongAverage = 0.0f;

	SAMPLE _bassHi = 0.0f;
	SAMPLE _bassMax = 0.0f;
	SAMPLE _bassSoftFall = 0.0f;
	SAMPLE _bassShortAverage = 0.0f;
	SAMPLE _bassLongAverage = 0.0f;

	SAMPLE _trebleHi = 0.0f;
	SAMPLE _trebleMax = 0.0f;
	SAMPLE _trebleSoftFall = 0.0f;
	SAMPLE _trebleShortAverage = 0.0f;
	SAMPLE _trebleLongAverage = 0.0f;

	SAMPLE _midHi = 0.0f;
	SAMPLE _midMax = 0.0f;
	SAMPLE _midSoftFall = 0.0f;
	SAMPLE _midShortAverage = 0.0f;
	SAMPLE _midLongAverage = 0.0f;

	float _subSplit = 58.82;
	float _bassSplit = 23.25;
	float _midSplit = 6.09;
	float _trebleSplit = 2;

#define peakPTDefault 0.85f
#define subPTDefault 0.676f
#define midSTDefault -0.261f
#define balWTDefault -0.410f
#define balETDefault -0.763f


	float peakPTolerance = peakPTDefault;
	float subPTolerance = subPTDefault;
	float midSTolerance = midSTDefault;
	float balanceWTolerance = balWTDefault;
	float balanceETolerance = balETDefault;

	float AConfidenceBoost = 3;
	float EConfidenceBoost = 3;
	float SConfidenceBoost = 6;
	float PConfidenceBoost = 40;
	float WConfidenceBoost = 6;

	sf::Clock phSinceChanged;
	float phSwitchDelay = 0.1;

	std::vector<int> _lastPhonemes;
	int _prevPhoneme;

	float _softFallAmount = 10.0f;
	float _smoothFactor = 24.0f;

	SAMPLE _overallHi = 0.0f;
	PaStreamParameters _params = {};
	PaDeviceIndex _devIdx = -1;
	std::string _lastDeviceName = "";
	bool _missingDeviceShown = false;
	int _nDevices = 0;
	std::vector<std::pair<std::string, int>> _deviceList;
	paTestData* _streamData = nullptr;
	PaStream* _audioStr = nullptr;
	bool _leftChannel = true;
	int _numChannels = 2;
	float _currentSampleRate = 44100;

	SAMPLE _fixedMax = 1.0;
	bool _softMaximum = false;

	sf::Clock _quietTimer;
	sf::Clock _recordTimer;
	sf::Clock _inputCheckTimer;
	bool _muted = false;
	float _muteWaitSeconds = 5;

	bool _doFiltering = false;

	bool _compression = false;

	bool _processedNew = false;

	inline int GetAudioDeviceIdx(const std::string& name)
	{
		for (auto& dev : _deviceList)
		{
			if (dev.first == name)
				return dev.second;
		}
		return -1;
	}

	inline std::string GetAudioDeviceName(const int& idx)
	{
		for (auto& dev : _deviceList)
		{
			if (dev.second == idx)
				return dev.first;
		}
		return "";
	}

	inline std::pair<std::string, int>* GetAudioDevice(const std::string& name)
	{
		for (auto& dev : _deviceList)
		{
			if (dev.first == name)
				return &dev;
		}
		return nullptr;
	}

	inline std::pair<std::string, int>* GetAudioDevice(const int& idx)
	{
		for (auto& dev : _deviceList)
		{
			if (dev.second == idx)
				return &dev;
		}
		return nullptr;
	}
};

struct UIConfig
{
	enum LayerUIType
	{
		LayersUI_Old,
		LayersUI_Menus,
		LayersUI_Buttons
	};

	std::map<LayerUIType, std::string> _layerUITypeNames = {
		{LayersUI_Old, "Legacy"},
		{LayersUI_Menus, "Menus"},
		{LayersUI_Buttons, "Buttons"}
	};

	LayerUIType _layersUIType = LayersUI_Buttons;


	sf::Image _ico;
	sf::Texture _moveIcon;
	sf::Sprite _moveIconSprite;
	sf::Vector2f _moveTabSize = { 80,32 };

	sf::Vector2f _helpBtnPosition = { 0,0 };

	sf::Font _font;
	bool _showMenuOnStart = true;
	bool _menuShowing = true;
	bool _advancedMenuShowing = false;
	bool _showFPS = false;
	bool _firstMenu = true;
	sf::Color* _editingColour;
	bool _showLayerBounds = true;
	bool _hilightHovered = false;

	bool _helpPopupActive = false;
	bool _presetPopupActive = false;
	float _advancedMenuHeight = 540;
	bool _advancedMenuTopRow = false;

	bool _advMenuPending_windowTab = false;
	bool _advMenuPending_appearanceTab = false;
	bool _advMenuPending_behaviourTab = false;
	bool _advMenuPending_integrationTab = false;
	bool _advMenuPending_phonemesTab = false;
	bool _advMenuPending_trackingTab = false;
	bool _advMenuPending_shortcutsTab = false;

	ImGuiID _advMenuID_windowTab = {};
	ImGuiID _advMenuID_appearanceTab = {};
	ImGuiID _advMenuID_behaviourTab = {};
	ImGuiID _advMenuID_integrationTab = {};
	ImGuiID _advMenuID_phonemesTab = {};
	ImGuiID _advMenuID_trackingTab = {};
	ImGuiID _advMenuID_shortcutsTab = {};

	sf::RectangleShape _topLeftBox;
	sf::RectangleShape _bottomRightBox;
	sf::RectangleShape _outlineBox;
	sf::RectangleShape _resizeBox;
	std::pair<bool, bool> _cornerGrabbed = { false, false };
	bool _moveGrabbed = false;
	sf::Vector2i _lastMiddleClickPosition = { -1, -1 };
	bool _middleClickGrabbed = false;

	std::string _settingsFile;
	std::vector<std::string> _presetNames;
	int _presetIdx = 0;
	std::vector<char> _settingsFileBoxName;
	bool _saveVisInfo = true;
	bool _saveWindowInfo = false;
	bool _clearVisInfo = false;
	bool _clearWindowInfo = false;
	bool _windowSettingsChanged = false;

	bool _audioExpanded = true;
	bool _audioDevListOpen = false;

	std::string _theme = "Default";
	std::string _fontName = "res/monof55.ttf";
	float _fontSize = 26.f;
	bool _fontReloadNeeded = false;

	bool _langPopupActive = false;
	std::string _selectedLangFile = "english.xml";

	struct ThemeDef
	{
		ImVec4 first = ImVec4(0.37f, 0.1f, 0.35f, 1.0f);
		ImVec4 second = ImVec4(0.75f, 0.2f, 0.7f, 1.0f);
		std::string fontName = "res/monof55.ttf";
		float fontSize = 26.f;
	};

	std::map<std::string, ThemeDef> _themes = {
		{"Default", { {0.37f, 0.1f, 0.35f, 1.0f}, {0.75f, 0.2f, 0.7f, 1.0f} }},
		{"Sunset",  { {0.35f, 0.05f, 0.3f, 1.0f},  {0.6f, 0.2f, 0.2f, 1.0f} }},
		{"Forest",  { {0.15f, 0.2f, 0.25f, 1.0f},  {0.2f, 0.5f, 0.3f, 1.0f} }},
		{"Iron",    { {0.15f, 0.15f, 0.175f, 1.0f}, {0.75f, 0.4f, 0.2f, 1.0f} }},
		{"Silver",  { {0.37f, 0.275f, 0.4f, 1.0f},  {0.55f, 0.6f, 0.65f, 1.0f} }},
		{"Volcano", { {0.35f, 0.05f, 0.1f, 1.0f},  {0.9f, 0.6f, 0.2f, 1.0f} }},
		{"Oxide",   { {0.25f, 0.35f, 0.4f, 1.0f},  {0.7f, 0.2f, 0.05f, 1.0f} }},
		{"Pretty",  { {0.5f, 0.25f, 0.45f, 1.0f},  {0.7f, 0.75f, 1.0f, 1.0f} }},
		{"Contrast",  { {0.3f, 0.2f, 0.4f, 1.0f},  {0.2f, 0.5f, 0.5f, 1.f}, "res/verdana.ttf", 30.f }},
	};

	std::string _lastTheme = "";
	bool _styleLoaded = false;

	sf::Texture fontTex;
	sf::Image fontimg;
	bool fontBuilt = false;

	std::map<int, std::string> _numbertypes = {
		{0, "Slider"},
		{1, "Drag (use Alt for fine adjustment)"},
		{2, "Input Only"}
	};

	std::map<int, std::string> _numbertooltips = {
		{0, "(Drag to adjust. CTRL + Click to type a value.)"},
		{1, "(Drag, or double-click to type.\nHold Alt for fine adjustment.)"},
		{2, "(Click to type a value.)"}
	};

	int _numberEditType = 1;

	bool _showDebugBars = false;
};

static void logToFile(AppConfig* appCfg, const std::string& msg, bool clear = false)
{
	if (appCfg != nullptr)
	{
		if(appCfg->_logFileLocation == "")
			appCfg->_logFileLocation = appCfg->_appLocation + "RahiTuber_Log.txt";

		if (clear)
		{
			if (appCfg->_logStream.is_open())
			{
				appCfg->_logStream.close();
			}

			std::error_code ec;
			fs::remove(appCfg->_logFileLocation, ec);

			std::ofstream outfile(appCfg->_logFileLocation);
			outfile << "" << std::endl;
			outfile.close();
		}

		if (appCfg->_logStream.is_open() == false)
		{
			appCfg->_logStream.open(appCfg->_logFileLocation);
		}

		std::string cmd = "";

#ifdef _DEBUG
		std::cout << msg << std::endl;
		OutputDebugStringA((msg + "\n").c_str());
#endif

		if (appCfg->_logStream.is_open())
		{
			appCfg->_logStream << msg << std::endl << std::flush;
		}
			
	}
}

static void logFmtToFile(AppConfig* appCfg, const char* fmt, ...)
{
	char buf[512];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, 512, fmt, args);
	va_end(args);
	logToFile(appCfg, std::string(buf), false);

}


template <typename T>
inline bool AddResetButton(const char* id, T& value, T resetValue, AppConfig* appConfig, ImGuiStyle* style = nullptr, bool enabled = true, ImVec2* cursorPos = nullptr, T* zeroValue = nullptr)
{
	bool pressed = false;
	auto curPos = ImGui::GetCursorPos();

	float btnSize = ImGui::GetFont()->FontSize * ImGui::GetIO().FontGlobalScale;

	ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_Text);
	if (style)
		col = style->Colors[ImGuiCol_Text];

	sf::Color btnColor = { sf::Uint8(255 * col.x), sf::Uint8(255 * col.y), sf::Uint8(255 * col.z) };

	ImGui::PushID(id);
	if (ImGui::ImageButton(id, *(appConfig->_textureMan.GetIcon(TextureManager::ICON_RESET)), sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor))
		if (enabled)
		{
			pressed = true;
			value = resetValue;
		}
	ImGui::PopID();
	float btnIndent = ImGui::GetItemRectSize().x + (style ? style->ItemSpacing.x : 0);


	if (zeroValue != nullptr)
	{
		ImGui::SameLine();
		ImGui::PushID(id + 1);
		if (ImGui::Button("0"))
			if (enabled)
			{
				pressed = true;
				value = {};
			}
		ImGui::PopID();

		curPos.x += btnIndent;
	}

	if (cursorPos)
	{
		*cursorPos = ImGui::GetCursorPos();
		cursorPos->x += btnIndent;
	}

	ToolTip(LangCStr("lm.ResetTT"), &appConfig->_hoverTimer);

	curPos.x += btnIndent;

	ImGui::SetCursorPos(curPos);

	float w = ImGui::CalcItemWidth();
	ImGui::SetNextItemWidth(w - btnIndent);

	return pressed;

}
