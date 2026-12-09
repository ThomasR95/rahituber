#ifndef __LANGUAGE_H__
#define __LANGUAGE_H__

#include <unordered_map>
#include <memory>
#include <list>
#include <string>

namespace Lang {
	static std::unique_ptr<std::unordered_map<std::string, std::pair<bool, std::string>>> langStringsSingleton;
}

class LangInstance
{
public:
	static std::unordered_map<std::string, std::pair<bool,std::string>>& Get()
	{
		if (!Lang::langStringsSingleton)
			Lang::langStringsSingleton = std::make_unique<std::unordered_map<std::string, std::pair<bool, std::string>>>();

		return *(Lang::langStringsSingleton.get());
	}
};

static const std::string& LangStr(const std::string& key)
{
	return LangInstance::Get()[key].second;
}
static const char* LangCStr(const std::string& key)
{
	return LangInstance::Get()[key].second.c_str();
}

static void SetLangStr(const std::string& key, const std::string& str)
{
	auto& phrase = LangInstance::Get()[key];
	phrase.first = true;
	phrase.second = str;
}

static void ResetLangFreshness()
{
	for (auto& phrase : LangInstance::Get())
	{
		phrase.second.first = false;
	}
}

static std::vector<std::pair<std::string, std::string>> GetExpired()
{
	std::vector<std::pair<std::string, std::string>> expired;
	for (auto& phrase : LangInstance::Get())
	{
		if (phrase.second.first == false)
			expired.push_back({ phrase.first, phrase.second.second });
	}
	return expired;
}

static const std::unordered_map<std::string, std::pair<bool, std::string>>& GetLangMap()
{
	return LangInstance::Get();
}

static void InitLangEN()
{
	SetLangStr("common.Menu", "Menu");
	SetLangStr("common.Interface", "Interface");
	SetLangStr("common.Hide", "Hide");
	SetLangStr("common.Show", "Show");
	SetLangStr("common.Close", "Close");
	SetLangStr("common.Exit", "Exit");
	SetLangStr("common.Popout", "Popout");
	SetLangStr("common.Dock", "Dock");
	SetLangStr("common.OK", "OK");
	SetLangStr("common.Sure", "Are you sure?");
	SetLangStr("common.Yes", "Yes");
	SetLangStr("common.Confirm", "Confirm");
	SetLangStr("common.No", "No");
	SetLangStr("common.Cancel", "Cancel");
	SetLangStr("common.New", "New");
	SetLangStr("common.Save", "Save");
	SetLangStr("common.SaveAs", "Save As");
	SetLangStr("common.Update", "Update");
	SetLangStr("common.Overwrite", "Overwrite");
	SetLangStr("common.Open", "Open");
	SetLangStr("common.Load", "Load");
	SetLangStr("common.Reload", "Reload");
	SetLangStr("common.Loading", "Loading");
	SetLangStr("common.Delete", "Delete");
	SetLangStr("common.None", "None");
	SetLangStr("common.Preset", "Preset");
	SetLangStr("common.Name", "Name");
	SetLangStr("common.Rename", "Rename");
	SetLangStr("common.Off", "Off");
	SetLangStr("common.Multiple", "Multiple");
	SetLangStr("common.CopySuffix", " Copy");
	SetLangStr("common.LoadingMsg", "RahiTuber is Loading");

	SetLangStr("menu.Fullscreen", "Fullscreen (F11)");
	SetLangStr("menu.FPS", "FPS");

	SetLangStr("help.Help", "Help");
	SetLangStr("help.HelpBtn", "Help & Tips");
	SetLangStr("help.Update", "Update %.3f Available!");
	SetLangStr("help.Downloads", "Go to Downloads page");
	SetLangStr("help.DownloadsTT", "Opens the RahiTuber Downloads page in your default web browser.");
	SetLangStr("help.Devlog", "Devlog (web link)");
	SetLangStr("help.DevlogTT", "Opens the RahiTuber Development log page\nin your default web browser.");
	SetLangStr("help.FAQ", "FAQ (web link)");
	SetLangStr("help.FAQTT", "Opens the RahiTuber FAQ page in your default web browser.");
	SetLangStr("help.Tutorials", "Tutorials (web link)");
	SetLangStr("help.TutorialsTT", "Opens the RahiTuber Tutorials page in your default web browser.");

	SetLangStr("help.TipTitle", "General tips:");
	SetLangStr("help.Tip1", "Hover over (or right-click) any control to see an explanation of what it does.");
	SetLangStr("help.Tip2", "CTRL+click any input field to manually type the value. For most sliders you can type a value outside of the sliding range.");

	SetLangStr("help.ControlTitle", "Window Controls:");
	SetLangStr("help.Controls", "Drag the squares in the top-left or bottom-right corner to resize the window.\nDrag with the middle mouse button, or use the move tab in the top centre, to move the whole window.");

	SetLangStr("help.Acknowledgement", "Acknowledgement");

	SetLangStr("menu.Preferences", "Preferences");

	SetLangStr("track.Tracking", "Tracking");
	SetLangStr("track.TrackingTT", "Global settings for Mouse/Controller tracking");
	SetLangStr("track.MouseTracking", "Mouse Tracking");
	SetLangStr("track.MouseTrackingTT", "Override setting to enable/disable all mouse tracking on layers.");
	SetLangStr("track.CtrlTracking", "Controller Tracking");
	SetLangStr("track.CtrlTrackingTT", "Override setting to enable/disable all controller tracking on layers.");
	SetLangStr("track.GlobalHdr", "Global Tracking Settings");
	SetLangStr("track.GlobalTxt", "These settings will apply to all layers with the 'Use Global Settings' option enabled.");

	SetLangStr("track.AxisRangeV", "Vertical Range");
	SetLangStr("track.AxisRangeVTT", "The range of vertical motion which should affect movement");
	SetLangStr("track.AxisRangeH", "Horizontal Range");
	SetLangStr("track.AxisRangeHTT", "The range of horizontal motion which should affect movement");

	SetLangStr("phnm.PhonemesTT", "Phoneme setup & calibration");
	SetLangStr("phnm.Phonemes", "Phonemes");

	SetLangStr("phnm.ShowDebug", "Show Debug Audio Display");
	SetLangStr("phnm.SubSplit", "Sub Split");
	SetLangStr("phnm.BassSplit", "Bass Split");
	SetLangStr("phnm.MidSplit", "Mid Split");
	SetLangStr("phnm.SubSplitTT", "Adjust where the border is between sub and bass frequencies.\nShow the debug audio bars to see the border.\nSub (blue) should be louder when saying 'oo',\nand bass (red) should be louder when saying 'Ah'.");
	SetLangStr("phnm.BassSplitTT", "Adjust where the border is between bass and mid frequencies.\nShow the debug audio bars to see the border.\nBass (red) should be louder when saying 'Ah',\nand mid (yellow) should be louder when saying 'Ee'.");
	SetLangStr("phnm.MidSplitTT", "Adjust where the border is between mid and treble frequencies.\nShow the debug audio bars to see the border.\nMid (yellow) should be louder when saying 'Ee',\nand treble (green) should be louder when saying 'SS'.");
	SetLangStr("phnm.Adjustment", "Adjustment");
	SetLangStr("phnm.Phoneme", "Phoneme");
	SetLangStr("phnm.Sensitivity", "Sensitivity");
	SetLangStr("phnm.Confidence", "Confidence");

	SetLangStr("phnm.ConfidenceSl", "Adjust Confidence");
	SetLangStr("phnm.ConfidenceSlTT", "Boost confidence for detecting this phoneme\n(i.e. reduces how many frames a phoneme must be detected\nbefore being displayed)");

	SetLangStr("phnm.SensitivitySl", "Adjust Sensitivity");
	SetLangStr("phnm.SensitivitySlTT", "Raise or lower the sensitivity for detecting this phoneme");

	SetLangStr("phnm.E", "E");
	SetLangStr("phnm.S", "S");
	SetLangStr("phnm.oo", "oo");
	SetLangStr("phnm.P", "P");
	SetLangStr("phnm.PBurst", "burst");
	SetLangStr("phnm.PLow", "low");

	SetLangStr("intg.IntegrationTT", "Settings related to integration with other software");
	SetLangStr("intg.Integration", "Integration");
	SetLangStr("intg.HTTP", "Control States via HTTP");
	SetLangStr("intg.HTTPTT_T", "Use this with your automation tools (check Tutorials)!");
	SetLangStr("intg.HTTPTT_1", "Listens for HTTP messages in the format:\nhttp://127.0.0.1:");
	SetLangStr("intg.HTTPTT_2", "/state?[stateIndex,active]\nhttp://127.0.0.1:");
	SetLangStr("intg.HTTPTT_3", "/state?[\"state name\",active]");
	SetLangStr("intg.HTTPPort", "HTTP Port");
	SetLangStr("intg.HTTPPortTT", "Set the port that RahiTuber listens for messages on");

	SetLangStr("intg.GamePadAPI", "Gamepad API");
	SetLangStr("intg.GamePadAPITT", "Select which method to read joystick status.");
	SetLangStr("intg.MouseAPI", "Mouse API");
	SetLangStr("intg.MouseAPITT", "Select which method to read mouse status.");
	SetLangStr("intg.MouseHandling", "Mouse Handling");
	SetLangStr("intg.MovementBased", "Movement-based");
	SetLangStr("intg.MovementTT", "Track Mouse movement instead of position\nThis is useful for games that lock your cursor");
	SetLangStr("intg.MReturnSpd", "Return Speed");
	SetLangStr("intg.MReturnSpdTT", "How fast the mouse returns to the GLOBAL neutral point");
	SetLangStr("intg.MDelay", "Delay");
	SetLangStr("intg.MDelayTT", "How long the mouse waits before starting to return");
	SetLangStr("intg.MEase", "Ease");
	SetLangStr("intg.MEaseTT", "How long the mouse accelerates/decelerates for");
	SetLangStr("intg.MDeadzone", "Deadzone");
	SetLangStr("intg.MDeadzoneTT", "How many dots the mouse must move before restarting the delay\n(Note: dots not pixels - this is raw device movement data)");
	SetLangStr("intg.MConstrain", "Constrain to bounds");
	SetLangStr("intg.MConstrainTT", "Constrain the simulated mouse within the 'distance factor' set in the Global tracking settings tab");
	SetLangStr("intg.GamePadThread", "Dedicated GamePad Thread");
	SetLangStr("intg.GamePadThreadTTT", "Requires restart when changing this and other input API settings.");
	SetLangStr("intg.GamePadThreadTT", "Handle GamePad inputs on a separate thread.\nCan improve application smoothness\nbut some reports of losing input while out of focus.");
	SetLangStr("intg.Spout", "Use Spout2");
	SetLangStr("intg.SpoutTT", "Send video output through Spout2.\n(Requires Spout2 plugin for your streaming software)");

	SetLangStr("appr.AppearanceTT", "Settings related to appearance and rendering");
	SetLangStr("appr.Appearance", "Appearance");
	SetLangStr("appr.Theme", "Theme");
	SetLangStr("appr.ThemeTT", "Set the colors of the interface.\n(psst: you can edit these in config.xml!)");
	SetLangStr("appr.LayerSetUI", "Layer Set UI");
	SetLangStr("appr.LayerSetUITT", "Choose the UI for Layer Set controls.");
	SetLangStr("appr.LayersUI_Old", "Legacy");
	SetLangStr("appr.LayersUI_Menus", "Menus");
	SetLangStr("appr.LayersUI_Buttons", "Buttons");
	SetLangStr("appr.UIScale", "UI Scale");
	SetLangStr("appr.UIScaleTT", "Change the size of the user interface.");
	SetLangStr("appr.Transparent", "Transparent");
	SetLangStr("appr.TransparentTT", "Turns the background transparent (Useful for screen capture).");
	SetLangStr("appr.BackgroundCol", "Background Color");
	SetLangStr("appr.BackgroundColTT", "Set a background color for the window.");
	SetLangStr("appr.LayerBounds", "Show Layer Bounds");
	SetLangStr("appr.LayerBoundsTT", "Shows a box around each layer, and\na marker for the pivot point.");
	SetLangStr("appr.Highlight", "Highlight Hovered");
	SetLangStr("appr.HighlightTT", "Highlight the layer bounds when the layer's menu\nis expanded or hovered");
	SetLangStr("appr.ShowFPS", "Show FPS");
	SetLangStr("appr.ShowFPSTT", "Shows an FPS counter (when menu is inactive).");
	SetLangStr("appr.Composite", "Composite onto Background");
	SetLangStr("appr.CompositeTT", "Composite the layers onto the application background color.");
	SetLangStr("appr.Premult", "Premultiply Alpha");
	SetLangStr("appr.PremultTT", "Multiply the output (captured) color by the alpha value.\nDisabling is useful for glow effects etc.");
	SetLangStr("appr.fxaa", "FXAA (Anti-Aliasing)");
	SetLangStr("appr.fxaaTT", "Use Fast approXimate Anti Aliasing.");
	SetLangStr("appr.Cutoff", "Default Alpha Cutoff");
	SetLangStr("appr.CutoffTT", "Define the minimum alpha (transparency) needed for visibility.\nValues below this will be fully transparent.\nUseful for removing unwanted soft edges from the Linear filter.");

	SetLangStr("wnd.WindowTT", "Settings related to the app window");
	SetLangStr("wnd.Window", "Window");
	SetLangStr("wnd.MenuStart", "Menu On Start");
	SetLangStr("wnd.MenuStartTT", "Start the application with the menu open.");
	SetLangStr("wnd.MonitorScale", "Follow Monitor Scale");
	SetLangStr("wnd.MonitorScaleTT", "RahiTuber attempts to match the resolution scaling\nsetting on your monitor.");
	SetLangStr("wnd.OnTop", "Always On Top");
	SetLangStr("wnd.OnTopTT", "Keeps the app above all other windows on your screen.");
	SetLangStr("wnd.VSync", "VSync");
	SetLangStr("wnd.VSyncTT", "Enable/Disable Vertical Sync.");
	SetLangStr("wnd.FPSLimit", "FPS Limit");
	SetLangStr("wnd.FPSLimitTT", "Set the FPS limit for the application.");
	SetLangStr("wnd.NameSep", "Name windows separately");
	SetLangStr("wnd.NameSepTT", "Name the window based on the Layer Set.\nUseful for if you want multiple instances of RahiTuber.");
	SetLangStr("wnd.Language", "Set Language");

	SetLangStr("bhv.BehaviourTT", "Settings related to app behaviour");
	SetLangStr("bhv.Behaviour", "Behaviour");
	SetLangStr("bhv.MinLayers", "Create minimal layers");
	SetLangStr("bhv.MinLayersTT1", "Recommended when creating more complex 'paper doll' style rigs");
	SetLangStr("bhv.MinLayersTT2", "New layers begin without any default movement or additional sprites");
	SetLangStr("bhv.CheckUpdates", "Check for updates");
	SetLangStr("bhv.CheckUpdatesTT", "Automatically check for updates when the application starts.");
	SetLangStr("bhv.NumberType", "Number Edit type");
	SetLangStr("bhv.NumberType0", "Slider");
	SetLangStr("bhv.NumberType1", "Drag (use Alt for fine adjustment)");
	SetLangStr("bhv.NumberType2", "Input Only");
	SetLangStr("bhv.NumberType0TT", "(Drag to adjust. CTRL + Click to type a value.)");
	SetLangStr("bhv.NumberType1TT", "(Drag, or double-click to type.\nHold Alt for fine adjustment.)");
	SetLangStr("bhv.NumberType2TT", "(Click to type a value.)");
	SetLangStr("bhv.NumberTypeTT", "Change the input method for most number fields");

	SetLangStr("bhv.Unload", "Unload images while hidden");
	SetLangStr("bhv.UnloadTT", "Remove images from RAM while they're not being used.\n  WARNING: expect a delay in visibility\n  while an unloaded image is reloading!");
	SetLangStr("bhv.UnloadTime", "Unload timeout");
	SetLangStr("bhv.UnloadTimeTT", "Set how long to wait before unloading an image.\n  If you set this to less than any\n  frequent states/blinks, expect stutter!");

	SetLangStr("bhv.AcceptDupes", "Accept duplicate layers when merging");
	SetLangStr("bhv.AcceptDupesTT", "Merged layers with duplicate GUIDs will be\nassigned a new guid instead of being discarded.");
	SetLangStr("bhv.PortablePath", "Make Portable saves image paths relative to:");
	SetLangStr("bhv.PortablePathRT", "RahiTuber");
	SetLangStr("bhv.PortablePathRTTT", "The location of RahiTuber_64.exe\n(old behaviour)");
	SetLangStr("bhv.PortablePathXML", "Portable XML");
	SetLangStr("bhv.PortablePathXMLTT", "The location of the\nportable XML being created\n(recommended)");

	SetLangStr("kbd.ShortcutsTT", "Keyboard Shortcuts");
	SetLangStr("kbd.Shortcuts", "Shortcuts");
	SetLangStr("kbd.PTT", "Push To Talk");
	SetLangStr("kbd.Button", "Button:");
	SetLangStr("kbd.Empty", "empty");
	SetLangStr("kbd.Record", "Record Key");

	SetLangStr("audio.Title", "Audio Input");
	SetLangStr("audio.DevNone", "None");
	SetLangStr("audio.DevTT", "Choose an audio input device.");
	SetLangStr("audio.RefreshTT", "Refresh input device list");
	SetLangStr("audio.MaxLevel", "Max Level");
	SetLangStr("audio.MaxLevelTT", "The maximum volume used in audio analysis.");
	SetLangStr("audio.SoftMax", "Soft Max");
	SetLangStr("audio.SoftMaxTT", "Allow the Max Level to increase temporarily if exceeded.");
	SetLangStr("audio.SoftFall", "Soft Fall");
	SetLangStr("audio.SoftFallTT", "Let audio level fall slowly after speaking.");
	SetLangStr("audio.Filter", "Audio Filter");
	SetLangStr("audio.FilterTT", "Basic low-latency filtering to cancel keyboard and mouse noise frequencies.");
	SetLangStr("audio.Compress", "Compression");
	SetLangStr("audio.CompressTT", "Use a compression curve for audio levels\n(the difference in effect reduces as the volume nears maximum).");
	SetLangStr("audio.NotFound", "Audio Device Not Found");
	SetLangStr("audio.NotFoundTxt", "The Audio Input device saved in your settings is not available.\nSwitch to the system default input device?");
	SetLangStr("audio.UseDefault", "Use Default");
	SetLangStr("audio.Ignore", "Ignore");

	SetLangStr("menuP.WndPresets", "Window Presets");
	SetLangStr("menuP.WndPresetsTxt", "Save or load presets for window attributes");
	SetLangStr("menuP.SavePreset", "Save Preset");
	SetLangStr("menuP.Name", "Name");
	SetLangStr("menuP.UseCurrent", "Use Current");

	SetLangStr("lm.Position", "Position");
	SetLangStr("lm.Rotation", "Rotation");
	SetLangStr("lm.Scale", "Scale");
	SetLangStr("lm.Constrain", "Constrain");
	SetLangStr("lm.ConstrainTT", "Keeps the Scale x/y values the same.");
	SetLangStr("lm.ResetTT", "Reset this value");

	SetLangStr("lm.Canvas", "Canvas Settings");
	SetLangStr("lm.CanvasTT", "Global position/scale/rotation settings\n(to change the size/position of the whole scene).");	
	SetLangStr("lm.CPosTT", "Change the position for all layers");
	SetLangStr("lm.CRotTT", "Change the rotation for all layers");
	SetLangStr("lm.CScaleTT", "Change the scale for all layers");
	SetLangStr("lm.CEditPreset", "Edit Canvas Preset");
	SetLangStr("lm.CNewPresetTT", "Make a new preset");
	SetLangStr("lm.CRenamePresetTT", "Rename the current preset");
	SetLangStr("lm.CSavePresetTT", "Save the current preset");
	SetLangStr("lm.CDeletePresetTT", "Delete the current preset");

	SetLangStr("lm.TagFilters", "Tags & Filters");
	SetLangStr("lm.TagFiltersTT", "View Tags used throughout the Layer Set.\nCan be used to filter & hide multiple layers.");

	SetLangStr("lm.NoTags", "No tags yet! Add some using the rename menu on each layer.");
	SetLangStr("lm.TagName", "Tag Name");
	SetLangStr("lm.Visible", "Visible");
	SetLangStr("lm.Filter", "Filter");
	SetLangStr("lm.DeleteTag", "Delete Tag");
	SetLangStr("lm.DeleteTagMsg1", "Are you sure you want to delete the tag '");
	SetLangStr("lm.DeleteTagMsg2", "' from all layers?");

	SetLangStr("lm.File", "File");
	SetLangStr("lm.MenuNewTT", "Start a new layer set.\n(discards unsaved changes!)");
	SetLangStr("lm.ConfirmNew1", "Start a new layer set");
	SetLangStr("lm.ConfirmNew2", "This will start a new layer set, discarding any unsaved changes.\nContinue?");
	SetLangStr("lm.MenuOpenTT", "Browse for a layer set (.xml) file.");
	SetLangStr("lm.MenuSaveTT", "Save the current layer set.");
	SetLangStr("lm.MenuSaveAsTT", "Save the current layer set with a new name.");
	SetLangStr("lm.MenuModel", "Model Options");
	SetLangStr("lm.MenuModelTT", "Options for porting and optimising your model");
	SetLangStr("lm.MenuReloadTT", "Reload the specified layer set.\n(discards unsaved changes!)");
	SetLangStr("lm.ConfirmReload", "This will start a new layer set, discarding any unsaved changes.\nContinue?");
	SetLangStr("lm.MenuLoadTT", "Load the specified layer set.\n(discards unsaved changes!)");
	SetLangStr("lm.Layer", "Layer"); 
	SetLangStr("lm.Layers", "Layers");
	SetLangStr("lm.LayerSet", "Layer Set");
	SetLangStr("lm.LayerSetTT", "Enter the name of a layer set to load.");
	SetLangStr("lm.AddLayer", "Add Layer");
	SetLangStr("lm.AddLayerTT", "Add a new Layer to the top of the list.");
	SetLangStr("lm.AddFolder", "Add Folder");
	SetLangStr("lm.NewFolder", "New Folder");
	SetLangStr("lm.AddFolderTT", "Add a new Folder to the top of the list.");
	SetLangStr("lm.RemoveLayers", "Remove All");
	SetLangStr("lm.RemoveLayersTT", "Remove all layers and folders from this Layer Set.");
	SetLangStr("lm.States", "States");
	SetLangStr("lm.EditStates", "Edit States");
	SetLangStr("lm.EditStatesTT", "Configure the States for this Layer Set.");
	SetLangStr("lm.RemoveStates", "Remove All");
	SetLangStr("lm.RemoveStatesTT", "Delete all States from this Layer Set.");

	SetLangStr("lm.DocError", "Could not read document: ");
	SetLangStr("lm.ConfigError", "Invalid config element in ");
	SetLangStr("lm.LayerError", "Invalid layers element in ");
	SetLangStr("lm.HotkeysError", "Invalid hotkeys element in ");

	SetLangStr("lm.DocSaveError", "Failed to save document: ");
	SetLangStr("lm.ConfigSaveError", "Could not save config element: ");
	SetLangStr("lm.LayerSaveError", "Could not save layers element: ");
	SetLangStr("lm.CanvasSaveError", "Could not save CanvasPresets element: ");
	SetLangStr("lm.HotkeysSaveError", "Could not save Hotkeys element: ");

	SetLangStr("lm.OptimiseWindowTitle", "RahiTuber Optimisation");
	SetLangStr("lm.OptimiseConfirmTitle", "Optimised Layers found");
	SetLangStr("lm.OptimiseConfirmMsg", "Some layers seem to have been optimised once before.\nOptimise them again?");
	SetLangStr("lm.OptimiseConfirmYes", "Yes, Re-optimise");
	SetLangStr("lm.OptimiseConfirmNo", "No, skip those ones");
	SetLangStr("lm.Optimising", "Optimising ");
	SetLangStr("lm.PleaseWait", "Please Wait");


	SetLangStr("texman.FailedLoad", "Failed to load ");
	SetLangStr("texman.LoadError", "Load error");
	SetLangStr("texman.TooLarge", " - Too large. Max: ");
	SetLangStr("texman.NotExist", "File does not exist");

	SetLangStr("model.MakePortable", "Make Portable");
	SetLangStr("model.RahiTuberDir1", " in RahiTuber's directory");
	SetLangStr("model.RahiTuberDir2", " RahiTuber's directory");
	SetLangStr("model.XMLDir", " the XML's location");
	SetLangStr("model.PortableTip1", "This function creates a version of your layer set where all file paths are relative to the location of the Layer Set XML file.\n\nThis works best when all your sprite images are located in a subfolder of the XML's directory.\nAs long as the XML stays in the same position relative to the images, it can be saved anywhere.\n\nWould you like to copy the images to a folder alongside your new XML?");
	SetLangStr("model.PortableTip2", "This function creates a version of your layer set where all file paths are relative to the location of RahiTuber.\n\nThis works best when all your sprite images are located in a subfolder of RahiTuber's directory.\n\nCopy them there now?");
	SetLangStr("model.PortableCopy", "Copy files and create portable XML");
	SetLangStr("model.PortableOnly", "Create portable XML only");
	SetLangStr("model.PortableTT1", "You will be prompted to save a new XML\nfile");
	SetLangStr("model.PortableTT2a", ".\nA folder will be created next to it with the\nsame name, and your sprites copied there.");
	SetLangStr("model.PortableTT2b", ". \nThe original sprite image locations will still be used,\nso this may yield awkward results if they are not already in a \nsubfolder of");
	SetLangStr("model.OptPortable", "Optimised Portable");
	SetLangStr("model.OptPortableTip", "This function creates a portable copy of your sprites and layer set, and automatically crops the transparency away.");
	SetLangStr("model.StorePivots", "Store old pivots to keep physics consistent");
	SetLangStr("model.StorePivotsTT", "With this enabled, each sprite will store its old pivot so that\nold physics settings continue to work.\nThis is not needed if you're optimising before setting up physics.");
	SetLangStr("model.Optimise", "Optimise");
	SetLangStr("model.CancelTT", "Cancels the popup and leaves your files unchanged.");

	SetLangStr("sprite.Idle", "Idle");
	SetLangStr("sprite.Talk", "Talk");
	SetLangStr("sprite.Blink", "Blink");
	SetLangStr("sprite.TalkBlink", "TalkBlink");
	SetLangStr("sprite.Scream", "Scream");
	SetLangStr("sprite.Open", "Open 'A'");
	SetLangStr("sprite.Wide", "Wide 'E'");
	SetLangStr("sprite.Sibilance", "Sibilance 'S'");
	SetLangStr("sprite.Plosive", "Plosive 'P/B'");
	SetLangStr("sprite.Narrow", "Narrow 'oo'");

	SetLangStr("sprite.AnimBtnTT", "Animation Settings");
	SetLangStr("sprite.OffsetBtnTT", "Offset Settings");
	SetLangStr("sprite.PathTT", "Edit the current image path (This will reload the sprite texture!)");

	SetLangStr("bm.b00Normal", "Normal");
	SetLangStr("bm.b01Lighten", "Lighten");
	SetLangStr("bm.b02Darken", "Darken");
	SetLangStr("bm.b03Add", "Add");
	SetLangStr("bm.b04Multiply", "Multiply");
	SetLangStr("bm.b05Subtract", "Subtract");
	SetLangStr("bm.b06Overwrite", "Overwrite");
	SetLangStr("bm.b07Erase", "Erase");
	SetLangStr("bm.b08Clip", "Clip to Backdrop");
	SetLangStr("bm.b09Stencil", "Stencil");

	SetLangStr("layer.RestartVis", "Restart anims on becoming visible");
	SetLangStr("layer.RestartVisTT", "Restarts all this layer's sprite-sheets whenever\nthis layer is made visible");
	
	SetLangStr("comp.Compositing", "Compositing...");
	SetLangStr("comp.ScaleFilter", "Scale Filter");
	SetLangStr("comp.Linear", "Linear");
	SetLangStr("comp.LinearTT", "Smooth (linear) interpolation when the image is not actual size");
	SetLangStr("comp.Nearest", "Nearest Pixel");
	SetLangStr("comp.NearestTT", "Nearest-neighbour interpolation, sharp pixels at any size");
	SetLangStr("comp.Cutoff", "Alpha Cutoff");
	SetLangStr("comp.CutoffTT", "Define the minimum alpha (transparency) needed for visibility.\nValues below this will be fully transparent.\nUseful for removing unwanted soft edges from the Linear filter.\nSet to 0.0 to use the default from Preferences.");
	SetLangStr("comp.BlendMode", "Blend Mode");
	SetLangStr("comp.BlendModeTT", "Define how this layer's color should be\nblended onto the layers below it");
	SetLangStr("comp.ClipLayer", "Clip Layer");
	SetLangStr("comp.ClipLayerTT", "Clip this layer to the transparency\nof any other layer");
	SetLangStr("comp.ClipInvert", "Invert Clip (Mask)");
	SetLangStr("comp.ClipInvertTT", "Use the clip layer as a mask (cutout) instead");
	SetLangStr("comp.ClipMulti", "Clip to Multiple");
	SetLangStr("comp.ClipMultiTT", "Select multiple layers to clip this layer to");

	SetLangStr("layer.TalkThreshold", "Talk Threshold");
	SetLangStr("layer.TalkThresholdTT", "Talk Threshold");

	SetLangStr("layer.TalkSprite", "Use Talk Sprite");
	SetLangStr("layer.TalkSpriteTT", "Swap to the 'talk' sprite when Talk Threshold is reached");
	SetLangStr("layer.SmoothInput", "Smooth Input");
	SetLangStr("layer.SmoothInputTT", "Smooth the audio input coming into this layer");
	SetLangStr("layer.SmoothInputTT2", "Set how much smoothing to apply.");
	SetLangStr("layer.MoreTalkSettings", "More Talk settings...");
	SetLangStr("layer.RestartTalkAnim", "Restart talk anim when activated");
	SetLangStr("layer.RestartTalkAnimTT", "Restarts the 'talk' anim when swapping to it");
	SetLangStr("layer.SmoothTint", "Smooth Tint");
	SetLangStr("layer.SmoothTintTT", "Smoothly transition between the Idle and Talk tint colors");
	SetLangStr("layer.PhonemeDetect", "Phoneme Detection");
	SetLangStr("layer.PhonemeDetectTT", "Use phoneme detection to switch sprites when talking");
	SetLangStr("layer.SeparateTint", "Separate Tints");
	SetLangStr("layer.SeparateTintTT", "Define separate tint colours for each phoneme");
	
	SetLangStr("layer.Screaming", "Screaming");
	SetLangStr("layer.ScreamingTT", "Swap to a different sprite when reaching a second audio threshold");
	SetLangStr("layer.ScreamThreshold", "Scream Threshold");
	SetLangStr("layer.ScreamThresholdTT", "The audio level needed to trigger the screaming state");
	SetLangStr("layer.MinScreamTime", "Min Time");
	SetLangStr("layer.MinScreamTimeTT", "The minimum time the scream sprite should appear for\n(To eliminate flickering at the threshold)");
	SetLangStr("layer.Vibrate", "Vibrate");
	SetLangStr("layer.VibrateTT", "Randomly shake the sprite whilst screaming");
	SetLangStr("layer.VibrateAmt", "Vibrate Amount");
	SetLangStr("layer.VibrateAmtTT", "The distance of the vibration");
	SetLangStr("layer.VibrateSpd", "Vibrate Speed");
	SetLangStr("layer.VibrateSpdTT", "The speed of the vibration");

	SetLangStr("layer.Blinking", "Blinking");
	SetLangStr("layer.BlinkingTT", "Show a blinking sprite at random intervals");
	SetLangStr("layer.BlinkTalk", "Blink While Talking");
	SetLangStr("layer.BlinkTalkTT", "Show another blinking sprite whilst talking");
	SetLangStr("layer.BlinkDur", "Blink Duration");
	SetLangStr("layer.BlinkDurTT", "The amount of time to show the blinking sprite");
	SetLangStr("layer.BlinkDelay", "Blink Delay");
	SetLangStr("layer.BlinkDelayTT", "The amount of time between blinks");
	SetLangStr("layer.BlinkVar", "Variation");
	SetLangStr("layer.BlinkVarTT", "Adds a random variation to the Blink Delay.\nThis sets the maximum variation allowed.");
	SetLangStr("layer.BlinkSyncTT", "Sync the blink timer of this layer to\nany other layer");

	SetLangStr("layer.SyncToLayer", "Sync to Layer");

	SetLangStr("layer.MotionInherit", "Motion Inherit");
	SetLangStr("layer.MotionInheritTT", "Copy the motion of another layer");
	SetLangStr("layer.ViewGraph", "View Inheritance Graph");
	SetLangStr("layer.GraphTitle", "Inheritance Graph");
	SetLangStr("layer.GraphClickTT", "Open and scroll to this layer");
	SetLangStr("layer.Desync", "Desync");
	SetLangStr("layer.DesyncTT", "The time before this layer follows the parent's motion");
	SetLangStr("layer.Drag", "Drag");
	SetLangStr("layer.DragTT", "Makes the layer slower to reach its target position");
	SetLangStr("layer.Spring", "Spring");
	SetLangStr("layer.SpringTT", "Makes the layer slower to change direction");
	SetLangStr("layer.DistLimit", "Distance limit");
	SetLangStr("layer.DistLimitTT", "Limits how far this layer can stray from the parent's position\n(Type -1 for no limit)");
	SetLangStr("layer.RotEffect", "Rotation effect");
	SetLangStr("layer.RotEffectTT", "The amount of rotation to apply\n(based on the pivot point's distance from the layer's center)");
	SetLangStr("layer.Stretch", "Stretch");
	SetLangStr("layer.StretchTT", "Stretch the sprite along with the motion.\nUses the pivot point as the center of stretch.");
	SetLangStr("stretch.Linear", "Linear");
	SetLangStr("stretch.PrsvVolume", "Preserve Volume");
	SetLangStr("layer.StretchStr", "Stretch strength");
	SetLangStr("layer.StretchStrTT", "Set the strength of the stretch effect.");
	SetLangStr("layer.StretchMin", "Min Scale");
	SetLangStr("layer.StretchMinTT", "Set the minimum scale that stretch can apply.");
	SetLangStr("layer.StretchMax", "Max Scale");
	SetLangStr("layer.StretchMaxTT", "Set the maximum scale that stretch can apply.");
	SetLangStr("layer.IgnorePivots", "Ignore pivots");
	SetLangStr("layer.IgnorePivotsTT", "Ignores the position of the layer's pivot point\nwhen calculating stretch and rotation.");
	SetLangStr("layer.ClearCropPivot", "Clear Pre-crop pivot");
	SetLangStr("layer.ClearCropPivotTT", "If you used the Optimise function,\nwe stored the old pivot to keep your physics consistent.\nUse this to clear that stored value and go back to real physics settings.");
	SetLangStr("layer.WeightSelectTT", "Manually set the direction of the heaviest\npart of the sprite.\n(Normally calculated from the pivot location)");
	SetLangStr("layer.HideWithParent", "Hide with Parent");
	SetLangStr("layer.HideWithParentTT", "Hide this layer when the parent is hidden.");
	SetLangStr("layer.InheritTint", "Inherit Tint");
	SetLangStr("layer.InheritTintTT", "Inherit the tint color of the parent layer.");
	SetLangStr("layer.AllowIndivMotion", "Allow Individual Motion");
	SetLangStr("layer.AllowIndivMotionTT", "Enable the original motion settings in addition to the parent.");

	SetLangStr("layer.IndivMotion", "Individual Motion");
	SetLangStr("layer.IndivMotionTT", "Set motion during talking, when idle,\nor to occur constantly.");
	SetLangStr("layer.IndivDisabledTT", "This is disabled by default while Motion Inherit is used.\nYou can re-enable it in the Motion Inherit settings.");
	SetLangStr("layer.IndivToggleTT1", "Disable Individual Motion alongide Motion Inherit\n(See Motion Inherit settings)");
	SetLangStr("layer.IndivToggleTT2", "Enable Individual Motion alongide Motion Inherit\n(See Motion Inherit settings)");
	SetLangStr("layer.Talking", "Talking");
	SetLangStr("layer.TalkingTT", "Move the sprite whilst talking");
	SetLangStr("layer.TalkingToggle", "Quickly enable/disable Talking motion");
	SetLangStr("motion.Loudness", "Loudness");
	SetLangStr("motion.Regular", "Regular");
	SetLangStr("motion.Once", "Once");
	SetLangStr("motion.NoneTT", "No Talking Motion");
	SetLangStr("motion.LoudnessTT", "Motion is determined by the audio level");
	SetLangStr("motion.RegularTT", "Fixed motion, on a regular time interval");
	SetLangStr("motion.OnceTT", "One bounce, when you start talking");
	SetLangStr("layer.MotionType", "Motion Type");
	SetLangStr("layer.MotionTypeTT", "Select the talking motion type");

	SetLangStr("layer.MoveTT", "The max distance the sprite will move");
	SetLangStr("layer.RotTT", "The amount the sprite will rotate");
	SetLangStr("layer.ScaleTT", "The amount added to the sprite's scale");
	SetLangStr("layer.CycleTime", "Cycle time");
	SetLangStr("layer.CycleTimeTT", "The time taken to complete one full motion");

	SetLangStr("layer.TalkSyncTT", "Sync the talk motion timer of this layer\nto any other layer");

	SetLangStr("layer.Idle", "Idle");
	SetLangStr("layer.IdleEnable", "Do Idle Motion");
	SetLangStr("layer.IdleToggle", "Quickly enable/disable Idle motion");
	SetLangStr("layer.IdleCircular", "Circular Motion");
	SetLangStr("layer.IdleCircularTT", "Move the sprite in a circle instead of a line");
	SetLangStr("layer.IdleWhilstTalking", "Continue Whilst Talking");
	SetLangStr("layer.IdleWhilstTalkingTT", "Idle animation continues whilst talking");
	SetLangStr("layer.IdleColor", "Change Color");
	SetLangStr("layer.IdleColorTT", "Interpolate the active sprite's Tint color with\nthis one along with the idle animation");
	SetLangStr("layer.IdleColorTint", "Tint");

	SetLangStr("layer.IdleSyncTT", "Sync the idle motion timer of this layer\nto any other layer");

	SetLangStr("layer.Constant", "Constant");
	SetLangStr("layer.ConstantReset", "Reset");
	SetLangStr("layer.ConstantResetTT", "Reset the stored constant motion");
	SetLangStr("layer.ConstantRot", "Rotation Speed");
	SetLangStr("layer.ConstantRotTT", "Continuously rotate the sprite with this speed \n(degrees per second)");

	SetLangStr("layer.Pinned", "Pinned");
	SetLangStr("layer.Unpinned", "Unpinned");
	SetLangStr("layer.PinTT", "Click to pin\n(keep this layer's images in memory)");
	SetLangStr("layer.UnPinTT", "Click to unpin\n(allow unloading this layer's images)");
	SetLangStr("layer.VisibleTT", "Show or hide the layer");
	SetLangStr("layer.UpTT", "Move this layer up");
	SetLangStr("layer.DownTT", "Move this layer down");
	SetLangStr("layer.RenameTT", "Rename, tag or color this layer");
	SetLangStr("layer.DuplicateTT", "Duplicate this layer");
	SetLangStr("layer.DeleteTT", "Delete this layer");

	SetLangStr("track.Tracking", "Tracking");
	SetLangStr("track.TrackingTT", "Move this layer with a mouse or controller.");
	SetLangStr("track.TrackingType", "Tracking Type");
	SetLangStr("track.Mouse", "Mouse");
	SetLangStr("track.MouseTT", "Track the mouse movement");
	SetLangStr("track.CtrlAxis", "Controller Axis");
	SetLangStr("track.CtrlAxisTT", "Track the movement of a controller analog stick");
	SetLangStr("track.Combined", "Combined");
	SetLangStr("track.CombinedTT", "Combine the first two options");
	SetLangStr("track.MouseEffect", "Mouse Effect");
	SetLangStr("track.MouseEffectTT", "Choose how much the mouse movement affects the tracking.");
	SetLangStr("track.CtrlEffect", "Controller Effect");
	SetLangStr("track.CtrlEffectTT", "Choose how much the joystick movement affects the tracking.");
	SetLangStr("track.GlobalTracking", "Use Global Tracking Setup");
	SetLangStr("track.NeutralPos", "Neutral position");
	SetLangStr("track.NeutralPosTT", "The 'starting point' - 0 movement when the mouse is here\nThese are screen co-ordinates relative to your main monitor.");
	SetLangStr("track.FollowWnd", "Follows Window");
	SetLangStr("track.FollowWndTT", "Moves the Neutral Position with the window.\nResetting Neutral position will center it on the window");
	SetLangStr("track.DistFactor", "Distance Factor");
	SetLangStr("track.DistFactorTT", "The maximum mouse distance from the Neutral position.\nThese are screen co-ordinates relative to your main monitor.");
	SetLangStr("track.Controller", "Controller");
	SetLangStr("track.CtrlSelect", "Controller Select");
	SetLangStr("track.FirstAvailable", "First Available");
	SetLangStr("track.Specific", "Specific");
	SetLangStr("track.CtrlSelectTT", "Choose how RahiTuber selects a controller to use.");
	SetLangStr("track.CtrlName", "Controller Name");
	SetLangStr("track.CtrlNameTT", "Choose which controller this layer tracks.\nRahiTuber will attempt to keep track of this controller by name\nbut rearranging them during use may lead to\nunexpected behaviour.");
	SetLangStr("track.CtrlAxisSelectTT", "Choose which axis this layer will track.");
	SetLangStr("track.AxisXY", "X/Y (Left stick)");
	SetLangStr("track.AxisUV", "U/V (Right stick)");
	SetLangStr("track.AxisDPad", "POV (DPad)");
	SetLangStr("track.Deadzone", "Axis Deadzone");
	SetLangStr("track.DeadzoneTT", "The amount your joystick will have to move before doing anything");
	SetLangStr("track.Motion", "Motion");
	SetLangStr("track.GlobalMotion", "Use Global Motion");
	SetLangStr("track.Smooth", "Smooth");
	SetLangStr("track.SmoothTT", "How much to smooth the movement");
	SetLangStr("track.MoveLimits", "Movement Limits");
	SetLangStr("track.MoveLimitsTT", "The maximum offset applied to the layer position.");
	SetLangStr("track.RotLimits", "Rotation Limits");
	SetLangStr("track.RotLimitsTT", "The maximum rotation applied to the layer.\n(First box is from horizontal movement, 2nd box from vertical)");
	SetLangStr("track.ScaleType", "Scale type");
	SetLangStr("track.ScaleTypeTT", "Choose the type of scaling");
	SetLangStr("track.ScaleUN", "Uniform (around Neutral posn.)");
	SetLangStr("track.ScaleSN", "Split (around Neutral posn.)");
	SetLangStr("track.ScaleUBL", "Uniform (from bottom-left)");
	SetLangStr("track.ScaleSBL", "Split (from bottom-left)");
	SetLangStr("track.ScaleTT", "The scale added to the layer.\n(First box is from horizontal movement, 2nd box from vertical)");
	SetLangStr("track.ScaleH", "Horizontal Scale");
	SetLangStr("track.ScaleHTT", "The scale added to the layer from\nhorizontal mouse/controller movement");
	SetLangStr("track.ScaleV", "Vertical Scale");
	SetLangStr("track.ScaleVTT", "The scale added to the layer from\nvertical mouse/controller movement");
	SetLangStr("track.Magnitude", "Magnitude");
	SetLangStr("track.MagDir", "Directional");
	SetLangStr("track.MagDirTT", "Scale is reversed when below/behind the Neutral Position");
	SetLangStr("track.MagAbs", "Absolute");
	SetLangStr("track.MagAbsTT", "Scale is based on the absolute distance from the Neutral Position");
	SetLangStr("track.ClampScale", "Clamp Scale");
	SetLangStr("track.ClampScaleTT", "Clamp the tracking scale to within a certain range.");
	SetLangStr("track.ScaleClamp", "Scale Clamp");
	SetLangStr("track.ScaleClampTT", "The minimum and maximum scale that can be added to the layer.\nSet min to 0.0 to avoid shrinking\nSet min to -1.0 to avoid flipping");
	SetLangStr("track.Elliptical", "Elliptical");
	SetLangStr("track.EllipticalTT", "Limits the movement to an ellipse based on the Movement Limits.");
	SetLangStr("track.VisibleOnly", "Only When Visible");
	SetLangStr("track.VisibleOnlyTT", "Stops tracking from affecting the layer if it's invisible.");

	SetLangStr("transform.Transforms", "Transforms");
	SetLangStr("transform.TransformsTT", "Set the Position, Scale and Rotation of the layer\n(also Pivot Point and Mouse Tracking)");
	SetLangStr("transform.FolderTransforms", "Folder Transforms");
	SetLangStr("transform.Pos", "Position");
	SetLangStr("transform.PosTT", "The position of this layer.");
	SetLangStr("transform.Move", "Move");
	SetLangStr("transform.Rot", "Rotation");
	SetLangStr("transform.RotTT", "The rotation of this layer.");
	SetLangStr("transform.Scale", "Scale");
	SetLangStr("transform.ScaleTT", "The scale of this layer.");
	SetLangStr("transform.Constrain", "Constrain");
	SetLangStr("transform.ConstrainTT", "Keeps the X and Y scale values the same");
	SetLangStr("transform.RotateChildren", "Rotate Children");
	SetLangStr("transform.RotateChildrenTT", "Apply this rotation value to any layers using\nthis as a Motion Parent.\n(This is different from the rotation in Individual Motion.\nChildrens' position will also be rotated.)");
	SetLangStr("transform.PivotPoint", "Pivot Point");
	SetLangStr("transform.PivotPointTT", "Sets the pivot point (switch between percentage and pixel values with the small buttons)");
	SetLangStr("transform.PreservePos", "Preserve Position");
	SetLangStr("transform.PreservePosTT", "Preserve the layer position while moving the pivot point.");

	SetLangStr("anim.PopupTitle", "Sprite Sheet Setup");
	SetLangStr("anim.HelpTxt", "If you need help creating a sprite sheet, here's a free tool by Final Parsec:");
	SetLangStr("anim.SpriteToolLink", "Sprite Sheet\nTool (web link)");
	SetLangStr("anim.GridSize", "Sheet Columns/Rows");
	SetLangStr("anim.GridSizeTT", "The number of rows & columns in the spritesheet");
	SetLangStr("anim.FrameCount", "Frame Count");
	SetLangStr("anim.FrameCountTT", "The number of frames in the animation");
	SetLangStr("anim.FPS", "FPS");
	SetLangStr("anim.FrameSize", "Frame Size (auto = [-1,-1])");
	SetLangStr("anim.FrameSizeTT", "The size of each animation frame (set to -1,-1 to calculate automatically)");
	SetLangStr("anim.Sync", "Sync Playback");
	SetLangStr("anim.SyncTT", "Syncronises playback of all animated sprites in this layer");
	SetLangStr("anim.Loop", "Loop");
	SetLangStr("anim.LoopTT", "Whether to loop the animation continously");

	SetLangStr("offset.PopupTitle", "Offset Setup");
	SetLangStr("offset.IdleOffset", "Offset from Idle Sprite");
	SetLangStr("offset.IdleOffsetTT", "The offset between this sprite and the Idle sprite");

	SetLangStr("rename.PopupTitle", "Rename Layer");
	SetLangStr("lm.Tags", "Tags");

	SetLangStr("layerSelect.Search", "Search...");
	SetLangStr("layerSelect.Off", "(Off)");

	SetLangStr("states.HTTPCopy", "Copy request");
	SetLangStr("states.HTTPTrigger", "Trigger");
	SetLangStr("states.HTTPTriggerTT", "Trigger the state when this request is called");
	SetLangStr("states.HTTPStop", "Stop");
	SetLangStr("states.HTTPStopTT", "Stop the state when this request is called\n(Necessary only for 'While Held')");
	SetLangStr("states.HTTPName", "Name");
	SetLangStr("states.HTTPNameTT", "Use the state's name in the request");
	SetLangStr("states.HTTPID", "ID");
	SetLangStr("states.HTTPIDTT", "Use the state's ID in the request");

	SetLangStr("states.PopupTitle", "States Setup");
	SetLangStr("states.PassThrough", "States pass through");
	SetLangStr("states.PassThroughTT", "When multiple states are defined with the same hotkey,\nonly the first will activate unless this is checked.");
	SetLangStr("states.HideNoChange", "Hide 'No Change'");
	SetLangStr("states.HideNoChangeTT", "Hide all layers with 'No Change' under\neach state effect");
	SetLangStr("states.IgnoreAxis", "Ignore joystick axis");
	SetLangStr("states.IgnoreAxisTT", "Ignore events from joystick analog axis movement");
	SetLangStr("states.Add", "Add");
	SetLangStr("states.AddTT", "Add a new state");
	SetLangStr("states.JoystickBtn", "Joystick Btn ");
	SetLangStr("states.JoystickAxis", "Joystick Axis ");
	SetLangStr("states.MouseBtn", "Mouse Btn ");
	SetLangStr("states.NoHotkey", "No hotkey");
	SetLangStr("states.Alt", "Alt, ");
	SetLangStr("states.Shift", "Shift, ");
	SetLangStr("states.Ctrl", "Ctrl, ");
	SetLangStr("states.SecondInterval", "s interval");
	SetLangStr("states.ClickRecord", " Click to\nrecord key");
	SetLangStr("states.PressKey", "(press a key)");
	SetLangStr("states.ClickRecordTT", "Set a hotkey");
	SetLangStr("states.Clear", "Clear");
	SetLangStr("states.ClearTT", "Clear the hotkey");
	SetLangStr("states.ActiveType", "Active Type:");
	SetLangStr("states.CanTrigger", "Can Trigger:");
	SetLangStr("states.Threshold", "Threshold:");
	SetLangStr("states.Hold", "Hold");
	SetLangStr("states.HoldTime", "Hold Time");
	SetLangStr("states.HoldTimeTT", "Keeps the state held for this long\nafter the button is released");
	SetLangStr("states.Timeout", "Timeout");
	SetLangStr("states.TimeoutTT", "Timeout applies only when activated by schedule");
	SetLangStr("states.TimeoutTT2", "Deactivates the state after\nthe specified time");
	SetLangStr("states.Schedule", "Schedule");
	SetLangStr("states.ScheduleTT", "Automatically enable the state on a timer");
	SetLangStr("states.ActiveTypeTT", "Change how the state is activated:\n- Toggle: The state will switch between active and\n    inactive each time the hotkey is pressed\n- While Held: The state will be active while the\n    hotkey is held, and inactive otherwise\n- Permanent: The effects of this state will be\n    permanently applied when the hotkey is pressed");
	SetLangStr("states.Toggle", "Toggle");
	SetLangStr("states.WhileHeld", "While Held");
	SetLangStr("states.Permanent", "Permanent");
	SetLangStr("states.TriggerTypeTT", "Change when the state can be triggered:\n- Always: Can always be triggered by the \n    schedule or the hotkey\n- While Talking: Can only be triggered above \n    the given voice threshold\n- While Idle: Can only be triggered below \n    the given voice threshold");
	SetLangStr("states.Always", "Always");
	SetLangStr("states.Talking", "While Talking");
	SetLangStr("states.Idle", "While Idle");
	SetLangStr("states.TimeSliderTT", "How long the state stays active for");
	SetLangStr("states.Interval", "Interval:");
	SetLangStr("states.IntervalTT", "Sets how long the state will be inactive before reactivating");
	SetLangStr("states.Variation", "Variation:");
	SetLangStr("states.VariationTT", "Adds a random variation to the Interval.\nThis sets the maximum variation.");
	SetLangStr("states.LayerName", "Layer Name");
	SetLangStr("states.Show", "Show");
	SetLangStr("states.Hide", "Hide");
	SetLangStr("states.NoChange", "No Change");
	SetLangStr("states.ShowTT", "Show this layer when the state is activated");
	SetLangStr("states.HideTT", "Hide this layer when the state is activated");
	SetLangStr("states.NoChangeTT", "Do not affect this layer");
	SetLangStr("states.LayerTabTT", "Show/Hide individual layers");
	SetLangStr("states.TagTabTT", "Show/Hide layers by tag\nNOTE: This supercedes individual layer state");
	SetLangStr("states.TagName", "Tag Name");
	SetLangStr("states.ShowTagTT", "Show layers in this tag when the state is activated");
	SetLangStr("states.HideTagTT", "Hide layers in this tag when the state is activated");
	SetLangStr("states.NoChangeTagTT", "Do not affect layers in this tag");
	SetLangStr("states.DeleteTT", "Delete this state");
	SetLangStr("states.EnableTT", "Enable this state to be triggered");

	SetLangStr("files.SwitchTo", "Switch to ");
	SetLangStr("files.GoUp", ".. [go up]");
	SetLangStr("files.LayerSetName", "Layer Set Name");
	SetLangStr("files.ClearCurrent", "Clear Current");
	SetLangStr("files.MergeLayerSet", "Merge with current set");
	SetLangStr("files.LoadLayers", "Load Layer Set");
	SetLangStr("files.SaveLayers", "Save Layer Set");
	SetLangStr("files.NewLayers", "New Layer Set");
	SetLangStr("files.ReloadLayers", "Reload Layer Set");

}


#endif