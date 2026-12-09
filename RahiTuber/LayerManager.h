#pragma once

#include "SFML/Graphics.hpp"
#include "SFML/Main.hpp"
#include "SFML/System.hpp"

#include "imgui.h"
#include "imgui-SFML.h"

#include "SpriteSheet.h"

#include "tinyxml2.h"

#include <deque>
#include <set>

#include "Config.h"

#include "TextureManager.h"

#include "Shaders.h"
#include "GamePad.h"

#include <filesystem>
namespace fs = std::filesystem;

#include <thread>
#include <functional>


enum PhonemeMask : int
{
	PH_NONE = 0,
	PH_A = 1 << 0,
	PH_E = 1 << 1,
	PH_S = 1 << 2,
	PH_P = 1 << 3,
	PH_W = 1 << 4
};

class EffectManager;

static std::map<std::string, sf::BlendMode> g_blendmodes = {
	{"bm.b00Normal", sf::BlendMode(sf::BlendMode::One, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add,
												sf::BlendMode::One, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add)},
	{"bm.b01Lighten", sf::BlendMode(sf::BlendMode::One, sf::BlendMode::One, sf::BlendMode::Max,
												sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::Add)},
	{"bm.b02Darken", sf::BlendMode(sf::BlendMode::One, sf::BlendMode::One, sf::BlendMode::Min,
												sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::Add)},
	{"bm.b03Add", sf::BlendMode(sf::BlendMode::SrcAlpha, sf::BlendMode::One, sf::BlendMode::Add,
												sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::ReverseSubtract)},
	{"bm.b04Multiply", sf::BlendMode(sf::BlendMode::DstColor, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add,
												sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::ReverseSubtract)},
	{"bm.b05Subtract", sf::BlendMode(sf::BlendMode::SrcAlpha, sf::BlendMode::One, sf::BlendMode::ReverseSubtract,
												sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::ReverseSubtract)},
	{"bm.b06Overwrite", sf::BlendMode(sf::BlendMode::One, sf::BlendMode::Zero, sf::BlendMode::Add,
												sf::BlendMode::One, sf::BlendMode::Zero, sf::BlendMode::Add)},
	{"bm.b07Erase", sf::BlendMode(sf::BlendMode::Zero, sf::BlendMode::One, sf::BlendMode::Add,
												sf::BlendMode::Zero, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add)},
	{"bm.b08Clip", sf::BlendMode(sf::BlendMode::DstAlpha, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add,
												sf::BlendMode::DstAlpha, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add)},
	{"bm.b09Stencil", sf::BlendMode(sf::BlendMode::One, sf::BlendMode::OneMinusSrcAlpha, sf::BlendMode::Add,
												sf::BlendMode::SrcAlpha, sf::BlendMode::DstAlpha, sf::BlendMode::Min)},
};

enum MotionStretchType {
	MS_None,
	MS_Linear,
	MS_PreserveVolume,
	//MS_Circular,
	MotionStretch_End
};

static const char* const g_motionStretchNames[MotionStretch_End] = {
	"common.None", "stretch.Linear", "stretch.PrsvVolume"//, "Circular"
};

static const char* const g_trackingNames[4] = {
	"common.None", "track.Mouse", "track.CtrlAxis", "track.Combined"
};

static const char* const g_trackingAxisNames[3] = {
	"track.AxisXY", "track.AxisUV", "track.AxisDPad",
};

static const char* const g_trackingScaleNames[4] = {
	"track.ScaleUN", "track.ScaleSN", "track.ScaleUBL", "track.ScaleSBL",
};

static const char* const g_trackingSelectNames[2] = {
	"track.FirstAvailable", "track.Specific"
};

enum SpriteType : int
{
	SP_IDLE,
	SP_TALK,
	SP_BLINK,
	SP_TALKBLINK,
	SP_SCREAM,

	SP_PH_A,
	SP_PH_E,
	SP_PH_S,
	SP_PH_P,
	SP_PH_W,

	SP_SC_PH_A,
	SP_SC_PH_E,
	SP_SC_PH_S,
	SP_SC_PH_P,
	SP_SC_PH_W,

	SP_END
};

static const char* g_spriteNames[SP_END] = {
	"sprite.Idle", "sprite.Talk", "sprite.Blink", "sprite.TalkBlink", "sprite.Scream", "sprite.Open", "sprite.Wide", "sprite.Sibilance", "sprite.Plosive", "sprite.Narrow", "sprite.Open", "sprite.Wide", "sprite.Sibilance", "sprite.Plosive", "sprite.Narrow",
};
static const char* const g_spriteElements[SP_END] = {
	"Idle", "Talk", "Blink", "TalkBlink", "Scream", "Open", "Wide", "Sibilance", "Plosive", "Narrow", "OpenScream", "WideScream", "SibilanceScream", "PlosiveScream", "NarrowScream"
};

class LayerManager
{
public:

	LayerManager() {}

	~LayerManager();

	struct CropInfo
	{
		sf::Vector2u origSize = {};
		sf::IntRect cropRect = sf::IntRect(0,0,0,0);
		std::string croppedPath = "";
		bool reloadNeeded = false;
	};

	struct SpriteInfo
	{
		std::string path = u8"";
		std::shared_ptr<SpriteSheet> sprite = std::make_shared<SpriteSheet>();
		ImVec4 tint = { 1,1,1,1 };

		bool importOpen = false;
		bool spriteOpen = false;
		bool oldSpriteOpen = false;
		bool offsetOpen = false;
		bool oldOffsetOpen = false;

		SpriteSheet* operator->() { return sprite.get(); }
		SpriteSheet* get() { return sprite.get(); }
		SpriteSheet& operator*() { return *sprite; }

		explicit operator bool() const
		{
			return sprite.get();
		}

		LayerManager::SpriteInfo Copy() const;

	};

	struct LayerInfo
	{
		enum BounceType
		{
			BounceNone = 0,
			BounceLoudness = 1,
			BounceRegular = 2,
			BounceOnce = 3
		};

		enum TrackingMode {
			TRACKING_NONE = 0,
			TRACKING_MOUSE = 1,
			TRACKING_CONTROLLER = 2,
			TRACKING_BOTH = 3
		};

		enum TrackingAxis {
			AXIS_XY,
			AXIS_UV,
			AXIS_POV,

			AXIS_END
		};

		enum TrackingControllerSelect {
			TRACKINGSELECT_FIRST,
			TRACKINGSELECT_SPECIFIC,

			TRACKINGSELECT_END
		};

		enum TrackingScaleMode {
			TRACKINGSCALE_SIMPLE,
			TRACKINGSCALE_SPLIT,

			TRACKINGSCALE_SIMPLE_BOTTOMLEFT,
			TRACKINGSCALE_SPLIT_BOTTOMLEFT,

			TRACKINGSCALE_END
		};

		std::string _id = "";

		LayerManager* _pLayerMan = nullptr;

		std::string _clipID = "";
		bool _clipToMultiple = false;
		std::vector<std::string> _clipIDs;
		sf::RectangleShape _clipRect;
		bool _isClipInverted = false;

		bool _isFolder = false;
		std::string _inFolder = "";
		std::vector<std::string> _folderContents;

		bool _visible = true;
		bool _oldVisible = false;
		std::string _name = "Layer";

		std::set<std::string> _tags = {};
		bool _addingTag = false;
		char tagBuf[256];

		bool _swapWhenTalking = false;
		float _talkThreshold = 0.15f;
		bool _restartTalkAnim = false;
		bool _wasTalking = false;
		bool _smoothTalkTint = false;
		bool _usePhonemes = false;
		bool _separatePhonemeTints = false;

		bool _useBlinkFrame = false;
		bool _blinkWhileTalking = false;
		float _blinkDuration = 0.2;
		float _blinkDelay = 6.0;
		float _blinkVariation = 4.0;
		sf::Clock _blinkTimer;
		bool _isBlinking = false;
		float _blinkVarDelay = 0;
		bool _pendingBlinkRestart = false;

		std::string motionTimerID = "";
		std::string bounceTimerID = "";
		std::string blinkSyncID = "";

		BounceType _lastEnabledBounceType = BounceLoudness;
		BounceType _bounceType = BounceNone;
		sf::Vector2f _bounceMove = { 0.f, 80.f };
		float _bounceRotation = 0.0;
		sf::Vector2f _bounceScale = { 0.0, 0.0 };
		bool _bounceScaleConstrain = true;
		float _bounceFrequency = 0.333;
		bool _isBouncing = false;
		int _prevNumBounces = 0;

		bool _idleMotionEnabled = false;
		float _breathFrequency = 4.0;
		bool _isBreathing = false;
		sf::Vector2f _breathAmount = { 0.0f, 0.0f };
		sf::Vector2f _breathScale = { 0.1, 0.1 };
		sf::Vector2f _breathMove = { 0.0, 30.0 };
		float _breathRotation = 0.0;
		ImVec4 _breathTint = { 1,1,1,1 };
		bool _doBreathTint = false;
		bool _breathScaleConstrain = true;
		bool _breathCircular = false;
		bool _breatheWhileTalking = false;

		float _motionX = 0;
		float _motionY = 0;
		sf::Clock _motionTimer;
		sf::Clock _bounceTimer;

		bool _scream = false;
		float _screamThreshold = 0.85;
		bool _isScreaming = false;
		bool _screamVibrate = true;
		float _screamVibrateAmount = 5;
		float _screamVibrateSpeed = 1;
		float _minScreamTime = 0.2;
		sf::Clock _screamTimer;
		bool _isScreamVibrating = false;
		int _prevNumScreamVibrationCycles = 0;
		sf::Clock _screamVibrateTimer;

		std::map<SpriteType, SpriteInfo> _sprites;

		SpriteSheet* _activeSprite = nullptr;

		sf::Vector2f _scale = { 1.f, 1.f };
		sf::Vector2f _pos;
		double _rot = 0.0;
		bool _keepAspect = true;

		sf::Transform _pivotTransform;

		sf::Vector2<double> _pivot = { 0.5, 0.5 };
		bool _pivotPx = false;

		sf::BlendMode _blendMode = g_blendmodes["bm.b00Normal"];
		/*Shader _blendingShader;
		bool _blendingShaderLoaded = false;*/

		int _scaleFiltering = 1;
		float _alphaClip = 0.0;

		bool _renamePopupOpen = false;
		bool _renameFirstOpened = false;
		std::string _renamingString = "";

		std::string _spriteBrowsePath = "";

		bool _scrollToHere = false;
		bool _inheritanceGraphOpen = false;
		bool _inheritanceGraphWasOpen = false;
		ImVec2 _inheritanceGraphStartPos;
		std::vector<LayerInfo*> _lastCalculatedParents;

		bool AnyPopupOpen() const
		{
			bool anyspriteOpen = false;
			for (auto& sp : _sprites)
			{
				if (sp.second.importOpen || sp.second.spriteOpen)
					return true;
			}
			return	_renamePopupOpen || _inheritanceGraphOpen;
		}

		void CloseAllPopups()
		{
			for (auto& sp : _sprites)
			{
				sp.second.importOpen = sp.second.spriteOpen = false;
			}
			_renamePopupOpen = _inheritanceGraphOpen = false;
		}

		void CalculateLayerDepth();

		bool EvaluateLayerVisibility();

		void DoIndividualMotion(bool talking, bool screaming, float talkAmount, double& rot, sf::Vector2<double>& motionScale, ImVec4& activeSpriteCol, sf::Vector2<double>& motionPos, bool becameVisible);

		void CalculateInheritedMotion(sf::Vector2<double>& motionScale, sf::Vector2<double>& motionPos, double& motionRot, double& motionParentRot, ImVec4& motionTint, sf::Vector2<double>& physicsPos, bool becameVisible, SpriteSheet* lastActiveSprite, float timeMult);

		void DoConstantMotion(sf::Time& frameTime, sf::Vector2<double>& mpScale, sf::Vector2<double>& mpPos, double& mpRot);

		void CalculateDraw(float windowHeight, float windowWidth, float talkLevel, float talkMax, PhonemeMask phMask);

		void PostDraw();

		void DetermineVisibleSprites(bool talking, bool screaming, ImVec4& activeSpriteCol, float& talkAmount, PhonemeMask phMask);

		void AddTrackingMovement(sf::Vector2<double>& mpPos, double& mpRot, sf::Vector2<double>& mpScale);

		bool DrawGUI(ImGuiStyle& style, int layerID);

		void DrawTransformsGUI(float indentSize, ImGuiStyle& style);

		void LayerSelectCombo(const char* comboID, std::string& clipName, std::string& selectID, std::function<bool(const LayerManager::LayerInfo&)>& comboFilter, std::vector<std::string>* multiselect = nullptr);

		void DrawRenamePopupGUI();

		void SpriteSelectGUI(SpriteType UISprite, float imgBtnWidth, float animBtnWidth, sf::Color& btnColor, float uiScale, bool minimised = false, bool disableTint = false);

		void ImageBrowsePreviewBtn(bool& openFlag, const char* btnname, float imgBtnWidth, std::string& path, SpriteSheet* sprite);

		void DrawThresholdBar(float thresholdLevel, float thresholdTrigger, ImVec2& barPos, float uiScale, float barWidth);

		std::vector<int> _animGrid = { 1, 1 };
		int _animFCount = 1;
		float _animFPS = 12;
		std::vector<float> _animFrameSize = { -1, -1 };

		bool _animsSynced = false;
		bool _animLoop = true;
		bool _restartAnimsOnVisible = false;

		void AnimPopup(SpriteSheet& anim, bool& open, bool& oldOpen);

		void OffsetPopup(SpriteSheet& sprite, bool& open, bool& oldOpen);

		void SyncAnims(bool sync);

		void OptimiseSprites(bool skipOptimised = true);

		LayerManager::CropInfo CropTextureTransparency(sf::Texture* srcTex, std::string& imgpath);

		int _lastCalculatedDepth = 0;
		std::string _motionParent = "";
		float _motionDelay = 0;
		struct MotionLinkData
		{
			sf::Time _frameTime;
			sf::Vector2<double>  _scale = { 1.f, 1.f };
			sf::Vector2<double>  _pos = { 0,0 };
			sf::Vector2<double>  _physicsPos = { 0,0 };
			ImVec4 _tint;
			double _rot = 0.0;
			double _parentRot = 0.0;
			sf::Vector2<double>  _parentPos = { 0,0 };

			sf::Transform _fullTransform = {};
		};
		bool _hideWithParent = true;
		bool _inheritTint = false;
		float _motionDrag = 0.f;
		float _motionSpring = 0.f;
		float _distanceLimit = -1.f;
		float _rotationEffect = 0.f;
		sf::Vector2<double> _lastAccel = { 0.f, 0.f };
		bool _allowIndividualMotion = false;
		bool _physicsIgnorePivots = false;
		MotionStretchType _motionStretch = MS_None;
		sf::Vector2f _motionStretchStrength = { 1.0f, 1.0f };
		sf::Vector2f _stretchScaleMin = { 0.5f, 0.5f };
		sf::Vector2f _stretchScaleMax = { 2.0f, 2.0f };
		sf::Vector2f _weightDirection = { 0.f, 1.f };
		sf::Vector2<double> _preCropPivot = { -99999, 0 };
		bool _clearingPreCropPivot = false;

		std::deque<MotionLinkData> _motionLinkData;

		float _lastTalkFactor = 0.0;
		bool _smoothTalkFactor = false;
		float _smoothTalkFactorSize = 5;
		float _talkRunningAverage = 0.0;

		sf::Clock _frameTimer;
		sf::Clock _physicsTimer;

		sf::Vector2f _lastHeaderScreenPos;
		sf::Vector2f _lastHeaderPos;
		sf::Vector2f _lastHeaderSize;

		sf::Vector2f _constantScale = { 1.f, 1.f };
		sf::Vector2f _constantPos = { 0,0 };
		double _constantRot = 0;
		sf::Vector2f _storedConstantScale = { 1.f, 1.f };
		sf::Vector2f _storedConstantPos = { 0,0 };
		float _storedConstantRot = 0;

		bool _passRotationToChildLayers = false;

		bool _trackingEnabled = false;
		TrackingMode _trackingType = TRACKING_MOUSE;

		float _mouseEffect = 1.0;
		float _joypadEffect = 1.0;
		sf::Vector2f _trackingAmount = { 0.f, 0.f };

		bool _useGlobalTracking = true;
		bool _useGlobalTrackingMotion = false;

		struct TrackingSettings {
			sf::Vector2f _mouseAreaSize = { -1.f, -1.f };
			sf::Vector2f _mouseNeutralPos = { -1.f, -1.f };
			bool _mouseNeutralFollowsWindow = false;

			TrackingControllerSelect _trackingSelect = TRACKINGSELECT_FIRST;
			std::pair<int, GamePadID> _trackingJoystick;
			TrackingAxis _trackingAxis;
			float _axisDeadzone = { 0.f };

			sf::Vector2f _axisNeutral = { 0.0f, 0.0f };
			sf::Vector2f _axisRangeH = { -1.0f, 1.0f };
			sf::Vector2f _axisRangeV = { -1.0f, 1.0f };

		};

		struct TrackingMotion {
			sf::Vector2f _trackingMoveLimits = { 50.f, 50.f };
			sf::Vector2f _trackingRotation = { 0.0,0.0 };

			TrackingScaleMode _trackingScaleMode = TRACKINGSCALE_SIMPLE;
			sf::Vector2f _trackingScaleHorizontal = { 0.0,0.0 };
			sf::Vector2f _trackingScaleVertical = { 0.0,0.0 };
			bool _clampTrackingScale = false;
			sf::Vector2f _trackingScaleClamp = { -1.0f, 1.0f };
			int _trackingScaleAbsolute = 0;

			bool _followElliptical = false;
			bool _trackingOffWhenHidden = true;
			float _trackingSmooth = 0.2;

		};

		TrackingSettings* _trackingSettings = {};
		std::shared_ptr<TrackingSettings> _uniqueTracking = {};

		TrackingMotion* _trackingMotion= {};
		std::shared_ptr<TrackingMotion> _uniqueTrackingMotion = {};

		ImVec4 _layerColor = { 0,0,0,0 };

		bool _pinLoaded = false;
		void SetUnloadingTimer(int timer);
	};

	struct StatesInfo
	{
		bool _enabled = true;
		bool _active = false;
		bool _alternateHeld = false;

		sf::Keyboard::Key _key = sf::Keyboard::Unknown;
		sf::Keyboard::Scan::Scancode _scancode = sf::Keyboard::Scan::Unknown;
		bool _ctrl = false;
		bool _shift = false;
		bool _alt = false;

		int _jAxis = -1;
		float _jDir = 0.f;
		int _jButton = -1;
		int _jPadID = -1;
		int _mouseButton = -1;

		bool _renaming = false;
		std::string _name = "";

		enum State {
			Hide = 0,
			Show = 1,
			NoChange = 2
		};

		enum ActiveType {
			Toggle = 0,
			Held = 1,
			Permanent = 2
		};

		float _timeout = 5.0;
		bool _useTimeout = true;
		ActiveType _activeType = Toggle;
		bool _schedule = false;
		float _intervalTime = 2.0;
		float _intervalVariation = 0.0;
		float _currentIntervalTime = 0.0;
		std::map<std::string, State> _layerStates;
		std::map<std::string, State> _tagStates;
		bool _awaitingHotkey = false;

		bool _wasTriggered = false;

		enum CanTrigger {
			TRIGGER_ALWAYS,
			TRIGGER_WHILE_TALKING,
			TRIGGER_WHILE_IDLE
		};

		CanTrigger _canTrigger = TRIGGER_ALWAYS;
		float _threshold = 0.4f;

		bool _axisWasTriggered = false;

		bool _keyIsHeld = false;

		int _webRequestActive = 1;
		std::string _webRequest = "";


		sf::Clock _timer;
	};

	void Draw(sf::RenderTarget* target, float windowHeight, float windowWidth, float talkLevel, float talkMax, PhonemeMask phMask = PH_NONE);

	void DrawOldLayerSetUI();

	void UpdateWindowTitle();

	void CopyFileAndUpdatePath(std::string& filePath, std::filesystem::path targetFolder, std::filesystem::copy_options copyOpts);

	void ResolveAbsolutePath(std::filesystem::path& fsFilePath);

	void DoMenuBarLogic();

	void DrawButtonsLayerSetUI();

	void DrawGUI(ImGuiStyle& style, float maxHeight);

	void ResetMenuBarFlags();

	void DrawLoadingMessage();

	void DrawCanvasPresetGUI();

	void DrawMenusLayerSetUI();

	void DrawTrackingGUI(LayerInfo::TrackingSettings* _trackingSettings, LayerInfo::TrackingMotion* _trackingMotion, float indentSize, LayerManager::LayerInfo::TrackingMode& trackingType, bool& useGlobalTracking, bool& useGlobalMotion, ImGuiStyle& style, LayerInfo* layer = nullptr, bool isGlobalDialog = false);
	LayerInfo::TrackingSettings* GetTrackingSettings() { return _globalTracking.get(); }
	LayerInfo::TrackingMotion* GetTrackingMotion() { return _globalTrackingMotion.get(); }


	bool IsEmptyAndIdle()
	{
		return _loadingFinished == true && _layers.size() == 0;
	}

	bool IsLoading()
	{
		return _loadingFinished == false;
	}

	LayerInfo* AddLayer(const LayerInfo* toCopy = nullptr, bool isFolder = false, int insertPosition = -1);
	void GenerateGuid(std::string& guid);
	void RemoveLayer(int toRemove);
	void MoveLayerUp(int moveUp);
	void MoveLayerDown(int moveDown);
	void MoveLayerTo(int toMove, int position, bool skipFolders = false);

	bool HandleLayerDrag(float mouseX, float mouseY, bool mousePressed);
	int GetLayerUnderCursor(float mouseX, float mouseY);

	void RemoveLayer(LayerInfo* toRemove);
	void MoveLayerUp(LayerInfo* moveUp);
	void MoveLayerDown(LayerInfo* moveDown);

	void MakePortablePath(std::string& path, bool xmlRelative = false, fs::path xmlPath = fs::path());

	bool SaveLayers(const std::string& settingsFileName, bool makePortable = false, bool copyImages = false, bool optimise = false);
	bool LoadLayers(const std::string& settingsFileName);

	void SetUnloadingTimer(int timer);

	bool PendingHotkey() { return _waitingForHotkey; }
	void SetHotkeys(const sf::Event& evt)
	{
		if (evt.type == sf::Event::JoystickMoved && _statesIgnoreStick)
			return;

		_pendingMouseButton = -1;
		if (evt.type == sf::Event::KeyPressed)
		{
			_pendingKey = evt.key.code;
			_pendingKeyScan = evt.key.scancode;
			_pendingCtrl = evt.key.control;
			_pendingShift = evt.key.shift;
			_pendingAlt = evt.key.alt;
		}

		if (evt.type == sf::Event::MouseButtonPressed)
		{
			_pendingMouseButton = (int)evt.mouseButton.button;
			_pendingCtrl = sf::Keyboard::isKeyPressed(sf::Keyboard::LControl) || sf::Keyboard::isKeyPressed(sf::Keyboard::RControl);
			_pendingShift = sf::Keyboard::isKeyPressed(sf::Keyboard::LShift) || sf::Keyboard::isKeyPressed(sf::Keyboard::RShift);
			_pendingAlt = sf::Keyboard::isKeyPressed(sf::Keyboard::LAlt) || sf::Keyboard::isKeyPressed(sf::Keyboard::RAlt);
		}

		_pendingJPadID = -1;

		//_pendingJStick = evt.joystickMove.joystickId;
		if (evt.type == sf::Event::JoystickMoved)
		{
			_pendingJAxis = evt.joystickMove.axis;
			_pendingJDir = evt.joystickMove.position;
			_pendingJPadID = evt.joystickMove.joystickId;
		}

		//_pendingJButtonSID = evt.joystickButton.joystickId;
		if (evt.type == sf::Event::JoystickButtonPressed)
		{
			_pendingJButton = evt.joystickButton.button;
			_pendingJPadID = evt.joystickButton.joystickId;
		}
		else
			_pendingJButton = -1;
	}

	/* Event-based hotkey handling, less reliable
	void HandleHotkey(const sf::Event& key, bool keyDown);
	*/

	void CheckHotkeys();

	void ResetStates();

	int TabCompletionTextCallback(ImGuiInputTextCallbackData* data);

	void CloseAllPopups()
	{
		_statesMenuOpen = false;
		_oldStatesMenuOpen = false;
		_saveAsXMLOpen = false;
		_saveXMLOpen = false;
		_loadXMLOpen = false;
		_reloadXMLOpen = false;

		for (auto& l : _layers)
			l.CloseAllPopups();
	}

	LayerInfo* GetLayer(std::string id, int* idx = nullptr)
	{
		if (id == "")
			return nullptr;

		for (int l =0; l < _layers.size(); l++)
		{
			if (_layers[l]._id == id)
			{
				if (idx != nullptr)
					(*idx) = l;
				return &_layers[l];
			}
		}

		return nullptr;
	}

	const std::deque<LayerInfo>& GetLayers()
	{
		return _layers;
	}

	std::string LastUsedLayerSet() { return _loadedXMLRelPath; }
	std::string LayerSetName() { return _layerSetName; }
	void SetLayerSet(const std::string& xmlName) { _loadedXMLRelPath = xmlName; }

	void Init(AppConfig* appConf, UIConfig* uiConf);

	bool getAcceptMergeDuplicates() { return _mergeAcceptDuplicates; }
	void setAcceptMergeDuplicates(bool val) { _mergeAcceptDuplicates = val; }

private:

	bool _loadingFinished = true;
	std::thread* _loadingThread = nullptr;
	std::string _loadingPath = u8"";
	std::string _loadingProgress = u8"";

	int _copyStateNames = 1;

	float _lastTalkLevel = 0.0;
	float _lastTalkMax = 1.0;

	AppConfig* _appConfig = nullptr;
	UIConfig* _uiConfig = nullptr;

	std::map<int, std::mutex> _stateLocks;
	std::deque<StatesInfo> _states;

	std::deque<LayerInfo> _layers;

	std::map<std::string, bool> _tagList;
	std::map<std::string, bool> _tagDefaults;
	std::map<std::string, bool> _tagFilters;

	bool _tagDeleteOpen = false;
	std::string deleteTag = "";

	struct ClipRenderTextures {
		sf::RenderTexture _clipRT;
		sf::RenderTexture _soloLayerRT;
		bool _clipInitialized = false;
		bool _soloLayerInitialized = false;
	};

	std::map<std::string, ClipRenderTextures> _clipRenderTextures;

	sf::RenderTexture _blendingRT;
	Shader _blendingShader;
	bool _blendingShaderLoaded = false;

	TextureManager* _textureMan = nullptr;

	EffectManager* _effectMan = nullptr;

	bool _statesPassThrough = false;
	bool _statesHideUnaffected = false;
	bool _statesIgnoreStick = false;

	std::string _lastSavedLocation = u8"";
	std::string _loadedXMLRelPath = u8"lastLayers";
	std::string _loadedXMLRelDirectory = u8"";
	std::string _savingXMLPath = u8"";
	std::string _loadedXMLAbsDirectory = u8"";
	std::string _fullLoadedXMLPath = u8"";
	std::string _loadingBrowserPath = u8"";
	bool _loadedXMLExists = true;
	bool _loadXMLOpen = false;
	bool _saveXMLOpen = false;
	bool _saveAsXMLOpen = false;
	bool _newXMLOpen = false;
	bool _reloadXMLOpen = false;
	bool _makePortableOpen = false;
	bool _saveLayersPortable = false;
	bool _copyImagesPortable = false;
	bool _optimisePortable = false;
	bool _newLayerOpen = false;
	bool _newFolderOpen = false;
	bool _clearLayersOpen = false;
	bool _editStatesOpen = false;
	bool _clearStatesOpen = false;
	std::string _layerSetName = "lastLayers";
	bool _mergingLayerSet = false;
	bool _mergeAcceptDuplicates = false;
	bool _isPortableRelativeToXML = false;

	bool _canvasBarOpen = false;
	bool _tagsBarOpen = false;

	bool _canvasBarWasOpen = false;
	bool _tagsBarWasOpen = false;

	bool _statesMenuOpen = false;
	bool _oldStatesMenuOpen = false;
	float _statesMenuLeftoverSpace = 0;

	std::map<std::string, std::string> _comboSearchStrings;
	std::map<std::string, int> _comboLengths;

	bool _waitingForHotkey = false;
	sf::Keyboard::Key _pendingKey = sf::Keyboard::Unknown;
	sf::Keyboard::Scan::Scancode _pendingKeyScan = sf::Keyboard::Scan::Unknown;
	bool _pendingCtrl = false;
	bool _pendingShift = false;
	bool _pendingAlt = false;
	sf::Joystick::Axis _pendingJAxis = sf::Joystick::Axis::X;
	float _pendingJDir = 0.f;
	int _pendingJButton = -1;
	int _pendingJPadID = -1;
	int _pendingMouseButton = -1;

	struct GlobalPreset
	{
		std::string _name = "New Preset";
		sf::Vector2f _scale = { 1.f, 1.f };
		sf::Vector2f _pos = { 0.f,0.f };
		float _rot = 0.0;
	};

	std::deque<GlobalPreset> _globalPresets;
	int _currentGlobalPreset = -1;
	bool _canvasPresetMenuOpen = false;
	bool _canvasPresetMenuFirstOpen = true;

	sf::Vector2f _globalScale = { 1.f, 1.f };
	sf::Vector2f _globalPos = { 0.f,0.f };
	float _globalRot = 0.0;
	bool _globalKeepAspect = true;

	bool _pivotPreservePosition = true;

	std::unique_ptr<LayerInfo::TrackingSettings> _globalTracking = {};
	std::unique_ptr<LayerInfo::TrackingMotion> _globalTrackingMotion = {};

	std::map<std::string, bool> _defaultLayerStates;
	std::deque<StatesInfo*> _statesOrder;
	sf::Clock _statesTimer;
	bool _statesDirty = false;
	void DrawStatesGUI();

	void PopDeleteStyle();

	ImVec4 PushDeleteStyle();

	void DrawHTTPCopyHelpers(LayerManager::StatesInfo& state, ImVec4& disabledCol, int stateIdx);

	std::string _errorMessage = u8"";

	bool _outOfFocus = false;
	bool _lastDragMouseDown = false;
	int _draggedLayer = -1;
	sf::Vector2f _layerDragPos = { 0,0 };
	sf::Clock _layerDragTimer;
	bool _dragActive = false;

	float _maxCursorDragY = 0;

	std::vector<std::string> _hoveredLayers;

	std::map<std::string, LayerManager::CropInfo> _croppedImages;
	bool _storePreCropPivot = true;

	void AppendStateToOrder(StatesInfo* state)
	{
		for (StatesInfo* searchKey : _statesOrder)
			if (state == searchKey)
				return;

		_statesOrder.push_back(state);
	}

	void RemoveStateFromOrder(StatesInfo* state)
	{
		auto stateIt = _statesOrder.begin();
		while (stateIt != _statesOrder.end())
		{
			if (state == *stateIt)
			{
				_statesOrder.erase(stateIt);
				break;
			}
			stateIt++;
		}
	}

	void SaveDefaultStates()
	{
		bool anyActive = AnyStateActive();
		AnyStateActive();
		if (!anyActive)
		{
			for (auto& l : _layers)
			{
				_defaultLayerStates[l._id] = l._visible;
			}
		}
	}

	bool AnyStateActive()
	{
		for (auto& state : _states)
			if (state._active)
				return true;

		_statesOrder.clear();
		return false;
	}

	inline void SaveColor(tinyxml2::XMLElement* parent, tinyxml2::XMLDocument* doc, const char* colorName, const ImVec4& col)
	{
		auto colElement = parent->FirstChildElement(colorName);
		if (!colElement)
			colElement = parent->InsertFirstChild(doc->NewElement(colorName))->ToElement();

		colElement->SetAttribute("r", col.x);
		colElement->SetAttribute("g", col.y);
		colElement->SetAttribute("b", col.z);
		colElement->SetAttribute("a", col.w);
	}

	inline void LoadColor(tinyxml2::XMLElement* parent, tinyxml2::XMLDocument* doc, const char* colorName, ImVec4& col)
	{
		auto colElement = parent->FirstChildElement(colorName);
		if (!colElement)
			return;

		colElement->QueryAttribute("r", &col.x);
		colElement->QueryAttribute("g", &col.y);
		colElement->QueryAttribute("b", &col.z);
		colElement->QueryAttribute("a", &col.w);
	}

	inline void SaveAnimInfo(tinyxml2::XMLElement* parent, tinyxml2::XMLDocument* doc, const char* animName, const SpriteSheet& anim, bool animsSynced = false)
	{
		int fcount = anim.FrameCount();
		auto animElement = parent->FirstChildElement(animName);

		bool hasAnim = fcount > 1 || anim.GridSize() != sf::Vector2i(1, 1) || animsSynced == true;

		if (animElement && !hasAnim)
		{
			parent->DeleteChild(animElement);
			return;
		}

		if (!animElement && hasAnim)
			animElement = parent->InsertFirstChild(doc->NewElement(animName))->ToElement();
		else if(!animElement)
			return;

		animElement->SetAttribute("gridX", anim.GridSize().x);
		animElement->SetAttribute("gridY", anim.GridSize().y);
		animElement->SetAttribute("frameW", anim.Size().x);
		animElement->SetAttribute("frameH", anim.Size().y);
		animElement->SetAttribute("fps", anim.FPS());
		animElement->SetAttribute("fCount", fcount);
		animElement->SetAttribute("loop", anim._loop);
	}

	inline void LoadAnimInfo(tinyxml2::XMLElement* parent, tinyxml2::XMLDocument* doc, const char* animName, SpriteSheet& anim)
	{
		auto animElement = parent->FirstChildElement(animName);
		if (!animElement)
			return;

		int fCount;
		animElement->QueryAttribute("fCount", &fCount);

		std::vector<int> grid = { 1,1 };
		std::vector<float> frame = { -1,-1 };
		float fps;

		animElement->QueryAttribute("gridX", &grid[0]);
		animElement->QueryAttribute("gridY", &grid[1]);
		animElement->QueryAttribute("frameW", &frame[0]);
		animElement->QueryAttribute("frameH", &frame[1]);
		animElement->QueryAttribute("fps", &fps);
		animElement->QueryAttribute("loop", &anim._loop);

		anim.SetAttributes(fCount, grid[0], grid[1], fps, { frame[0], frame[1] });
	}

};

static sf::Texture* _resetIcon = nullptr;
static sf::Texture* _emptyIcon = nullptr;
static sf::Texture* _animIcon = nullptr;
static sf::Texture* _upIcon = nullptr;
static sf::Texture* _dnIcon = nullptr;
static sf::Texture* _editIcon = nullptr;
static sf::Texture* _delIcon = nullptr;
static sf::Texture* _dupeIcon = nullptr;
static sf::Texture* _newFileIcon = nullptr;
static sf::Texture* _openFileIcon = nullptr;
static sf::Texture* _saveIcon = nullptr;
static sf::Texture* _saveAsIcon = nullptr;
static sf::Texture* _makePortableIcon = nullptr;
static sf::Texture* _reloadIcon = nullptr;
static sf::Texture* _newLayerIcon = nullptr;
static sf::Texture* _newFolderIcon = nullptr;
static sf::Texture* _statesIcon = nullptr;
static sf::Texture* _plusIcon = nullptr;
static sf::Texture* _moveIcon = nullptr;
static sf::Texture* _dropIcon = nullptr;

static sf::Texture* _filterOnIcon = nullptr;
static sf::Texture* _filterOffIcon = nullptr;

static sf::Texture* _lockOpenIcon = nullptr;
static sf::Texture* _lockClosedIcon = nullptr;
static sf::Texture* _eyeOpenIcon = nullptr;
static sf::Texture* _eyeClosedIcon = nullptr;

static sf::Texture* _pinIcon = nullptr;
static sf::Texture* _pinOffIcon = nullptr;


inline float GetRandom01()
{
	return (0.002f * (rand() % 500));
}
inline float GetRandom11()
{
	return (0.002f * (rand() % 500 - 250));
}
