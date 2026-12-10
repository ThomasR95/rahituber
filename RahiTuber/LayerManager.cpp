
#include "LayerManager.h"
#include "file_browser_modal.h"
#include "tinyxml2.h"
#include <sstream>

#include "defines.h"

#include "language.h"
#include "Shaders.h"

#include "EffectManager.h"

#include <iostream>

#include "misc/single_file/imgui_single_file.h"

#ifdef _WIN32
#include <windows.h>

// For UUID
#include <Rpc.h>
#pragma comment(lib, "Rpcrt4.lib")
#else
#include <uuid/uuid.h>
#endif

#include "websocket.h"

LayerManager::~LayerManager()
{
	_textureMan->Reset();
	//_chatReader.Cleanup();
}

const std::vector<std::string> g_activeTypeNames
{
	"states.Toggle",
	"states.WhileHeld",
	"states.Permanent"
};

const std::vector<std::string> g_canTriggerNames
{
	"states.Always",
	"states.Talking",
	"states.Idle"
};

void SaveRTImage(sf::RenderTexture& rt, const std::string& name)
{
	rt.display();
	rt.getTexture().copyToImage().saveToFile(name);
}

//#define DEBUG_CLIP_RENDERING

void LayerManager::Draw(sf::RenderTarget* target, float windowHeight, float windowWidth, float talkLevel, float talkMax, PhonemeMask phMask)
{
	_lastTalkLevel = talkLevel;
	_lastTalkMax = talkMax;

	if (_loadingFinished == false)
	{
		return;
	}
	else if (_loadingThread != nullptr)
	{
		if (_loadingThread->joinable())
			_loadingThread->join();

		delete _loadingThread;
		_loadingThread = nullptr;
	}

	// reset to default states
	if (_statesDirty)
	{
		for (auto& l : _layers)
		{
			if (_defaultLayerStates.count(l._id))
				l._visible = _defaultLayerStates[l._id];
		}
		_statesDirty = false;
	}

	float talkFactor = 0;
	if (_lastTalkMax > 0)
	{
		talkFactor = _lastTalkLevel / _lastTalkMax;
		talkFactor = pow(talkFactor, 0.5);
	}

	// activate timed states
	for (size_t stateIdx = 0; stateIdx < _states.size(); stateIdx++)
	{
		auto& state = _states[stateIdx];
		if (!state._active && state._schedule && state._timer.getElapsedTime().asSeconds() > state._currentIntervalTime)
		{
			bool canTrigger = state._enabled;
			if (canTrigger && state._canTrigger != StatesInfo::CanTrigger::TRIGGER_ALWAYS)
			{
				if (state._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_TALKING)
					canTrigger &= talkFactor >= state._threshold;
				if (state._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_IDLE)
					canTrigger &= talkFactor < state._threshold;
			}

			if (canTrigger)
			{
				SaveDefaultStates();

				state._active = true;
				state._currentIntervalTime = state._intervalTime + GetRandom11() * state._intervalVariation;
				state._timer.restart();
				_statesOrder.push_back(&_states[stateIdx]);
			}
		}

		if (state._activeType == StatesInfo::Held && state._keyIsHeld)
			state._timer.restart();
	}

	// Do tag visibility
	for (auto& t : _tagList)
	{
		const std::string& tag = t.first;
		t.second = _tagDefaults[t.first];
	}

	// progressively display the states in order of activation
	auto statesOrderCopy = _statesOrder;
	int stateIdx = 0;
	for (auto state : statesOrderCopy)
	{
		if (state->_active &&																											//     Is active
			(state->_useTimeout || state->_schedule) &&															// AND On a schedule/using the spamTimeout
			state->_timer.getElapsedTime().asSeconds() >= state->_timeout &&				// AND Has timed out
			// AND Not currently being held on
			(state->_activeType == state->Toggle || (state->_activeType == state->Held && state->_keyIsHeld == false)))
		{
			state->_active = false;
			RemoveStateFromOrder(state);
			state->_timer.restart();
		}

		if (state->_active)
		{
			_statesDirty = true;
			std::scoped_lock lockState(_stateLocks[stateIdx]);

			for (auto& st : state->_layerStates)
			{
				LayerInfo* layer = GetLayer(st.first);
				if (layer && st.second != StatesInfo::NoChange)
				{
					layer->_visible = st.second;
				}
			}

			for (auto& ts : state->_tagStates)
			{
				if (ts.second != StatesInfo::NoChange)
				{
					_tagList[ts.first] = ts.second;
				}
			}

		}

		++stateIdx;
	}

	_effectMan->UpdateEffects(_layers);

	std::vector<LayerInfo*> calculateOrder;
	for (int l = _layers.size() - 1; l >= 0; l--)
		calculateOrder.push_back(&_layers[l]);

	std::sort(calculateOrder.begin(), calculateOrder.end(), [](const LayerInfo* lhs, const LayerInfo* rhs)
		{
			return (lhs->_lastCalculatedDepth < rhs->_lastCalculatedDepth);
		});

	for (auto layer : calculateOrder)
	{
		// Don't calculate if invisible
		bool reallyVisible = layer->EvaluateLayerVisibility();
		bool calculate = reallyVisible;

		// if invisible, re-enable calculation if any other layer needs it as a parent, clip or sync
		if (layer->blinkSyncID != "")
			calculate = true;

		if (!calculate)
		{
			for (int l = _layers.size() - 1; l >= 0; l--)
			{
				LayerInfo& checkLayer = _layers[l];
				//check if any layer relies on it as a parent
				if (checkLayer._motionParent == layer->_id 
					|| checkLayer._clipID == layer->_id 
					|| checkLayer.motionTimerID == layer->_id
					|| checkLayer.blinkSyncID == layer->_id
					|| checkLayer.bounceTimerID == layer->_id
					|| checkLayer._clipID == layer->_inFolder
					|| std::find(checkLayer._clipIDs.begin(), checkLayer._clipIDs.end(), layer->_id) != checkLayer._clipIDs.end()
					|| std::find(checkLayer._clipIDs.begin(), checkLayer._clipIDs.end(), layer->_inFolder) != checkLayer._clipIDs.end()
					)
				{
					calculate = true;
					break;
				}
			}
		}

		if (calculate)
			layer->CalculateDraw(windowHeight, windowWidth, talkLevel, talkMax, phMask);
		else
		{
			//minimal update to keep things rolling
			layer->_oldVisible = reallyVisible;
		}
	}

	// ------------------------------------ DRAW Loop ------------------------------------------------
	for (int l = _layers.size() - 1; l >= 0; l--)
	{
		LayerInfo& layer = _layers[l];

		bool visible = layer.EvaluateLayerVisibility();

		if (visible)
		{
			sf::RenderStates state = sf::RenderStates::Default;

			state.transform.translate(_globalPos);
			state.transform.translate(0.5 * target->getSize().x, 0.5 * target->getSize().y);
			state.transform.scale(_globalScale * _appConfig->mainWindowScaling);
			state.transform.rotate(_globalRot);
			state.transform.translate(-0.5 * target->getSize().x, -0.5 * target->getSize().y);

			auto usingBlendmode = layer._blendMode;

			bool blendModeNeedsPremult = 
				usingBlendmode == g_blendmodes.at("bm.b04Multiply")
				|| usingBlendmode == g_blendmodes.at("bm.b00Normal")
				|| usingBlendmode == g_blendmodes.at("bm.b01Lighten")
				|| usingBlendmode == g_blendmodes.at("bm.b02Darken")
				|| usingBlendmode == g_blendmodes.at("bm.b08Clip");


			LayerInfo* clipLayer = GetLayer(layer._clipID);
			if (layer._clipToMultiple && layer._clipIDs.size() > 0)
			{
				clipLayer = GetLayer(layer._clipIDs[0]);
			}

			bool sharpEdge = _appConfig->_sharpEdge && layer._scaleFiltering == 1;


			bool useBlendShader = false;

			//if (sharpEdge || blendModeNeedsPremult)
			{
				if (_blendingShaderLoaded == false)
				{
					_blendingShader.loadFromMemory(SFML_DefaultVert, SFML_PremultFrag);
					_blendingShaderLoaded = true;
				}

				_blendingShader.setUniform("premult", blendModeNeedsPremult);

				if (usingBlendmode == g_blendmodes.at("bm.b02Darken"))
					_blendingShader.setUniform("invert", true);
				else
					_blendingShader.setUniform("invert", false);

				_blendingShader.setUniform("sharpEdge", sharpEdge);

				float alphaClip = layer._alphaClip;
				if (alphaClip == 0.0)
					alphaClip = _appConfig->_alphaClip;

				_blendingShader.setUniform("alphaClip", alphaClip );

				_blendingShader.setUniform("invertAlpha", false);

				useBlendShader = true;
			}

			if (clipLayer == nullptr)
			{
				state.blendMode = usingBlendmode;

				if (useBlendShader)
					state.shader = _blendingShader.get();

				for(auto& sp : layer._sprites)
					sp.second->Draw(target, state);
			}
			else
			{
				auto clipID = clipLayer->_id;
				if(layer._clipToMultiple)
					clipID = layer._id;
				ClipRenderTextures& clipRTs = _clipRenderTextures[clipLayer->_id];

				if (clipRTs._clipInitialized == false || target->getSize() != clipRTs._clipRT.getSize())
				{
					clipRTs._clipRT.create(target->getSize().x, target->getSize().y);
					clipRTs._clipInitialized = true;
				}

				if (layer._isClipInverted)
					clipRTs._clipRT.clear({ 0,0,0,255 });
				else
					clipRTs._clipRT.clear({ 0,0,0,0 });

#ifdef DEBUG_CLIP_RENDERING
				if (layer._isClipInverted)
					SaveRTImage(clipRTs._clipRT, _appConfig->_appLocation+"01_clipRT_init.png");
#endif

				if (clipRTs._soloLayerInitialized == false || target->getSize() != clipRTs._soloLayerRT.getSize())
				{
					clipRTs._soloLayerRT.create(target->getSize().x, target->getSize().y);
					clipRTs._soloLayerInitialized = true;
				}
				clipRTs._soloLayerRT.clear({ 0,0,0,0 });

#ifdef DEBUG_CLIP_RENDERING
				if (layer._isClipInverted)
					SaveRTImage(clipRTs._soloLayerRT, _appConfig->_appLocation + "02_soloLayerRT_init.png");
#endif

				sf::RenderStates clipState = sf::RenderStates::Default;

				// Draw clip layer onto empty canvas
				clipState.transform.translate(_globalPos);
				clipState.transform.translate(0.5 * target->getSize().x, 0.5 * target->getSize().y);
				clipState.transform.scale(_globalScale * _appConfig->mainWindowScaling);
				clipState.transform.rotate(_globalRot);
				clipState.transform.translate(-0.5 * target->getSize().x, -0.5 * target->getSize().y);

				if (useBlendShader)
				{
					float alphaClip = clipLayer->_alphaClip;
					if (alphaClip == 0.0)
						alphaClip = _appConfig->_alphaClip;
					_blendingShader.setUniform("sharpEdge", sharpEdge);
					_blendingShader.setUniform("alphaClip", alphaClip);
					_blendingShader.setUniform("invertAlpha", layer._isClipInverted);
					clipState.shader = _blendingShader.get();
				}

				if(layer._isClipInverted)
					clipState.blendMode = g_blendmodes.at("bm.b09Stencil");
				else
					clipState.blendMode = g_blendmodes.at("bm.b00Normal");


				for(int cl = 0; cl < (layer._clipToMultiple ? layer._clipIDs.size() : 1); cl++)
				{
					if (layer._clipToMultiple)
						clipLayer = GetLayer(layer._clipIDs[cl]);

					// Draw clip layer onto an empty canvas
					if (clipLayer->_isFolder)
					{
						for (auto& cfLayer : _layers)
						{
							if (cfLayer._inFolder == clipLayer->_id)
							{
								for (auto& csp : cfLayer._sprites)
								{
									csp.second->Draw(&clipRTs._clipRT, clipState);
								}
							}
						}
					}
					else
					{
						for (auto& csp : clipLayer->_sprites)
						{
							csp.second->Draw(&clipRTs._clipRT, clipState);
						}
					}
				}
				
				


#ifdef DEBUG_CLIP_RENDERING
				if (layer._isClipInverted)
					SaveRTImage(clipRTs._clipRT, _appConfig->_appLocation + "03_clipRT_clipDrawn.png");
#endif

				layer._clipRect.setSize(sf::Vector2f(target->getSize().x, target->getSize().y));
				layer._clipRect.setPosition({ 0,0 });

				// Do not premultiply alpha here
				state.blendMode.colorSrcFactor = sf::BlendMode::One;
				if (useBlendShader)
				{
					float alphaClip = layer._alphaClip;
					if (alphaClip == 0.0)
						alphaClip = _appConfig->_alphaClip;
					_blendingShader.setUniform("sharpEdge", sharpEdge);
					_blendingShader.setUniform("alphaClip", alphaClip);
					_blendingShader.setUniform("invertAlpha", false);
					//_blendingShader.setUniform("premult", false);
					state.shader = _blendingShader.get();
				}

				// Draw layer to be clipped onto an empty canvas
				for (auto& sp : layer._sprites)
				{
					sp.second->Draw(&clipRTs._soloLayerRT, state);
				}

				clipRTs._soloLayerRT.display();

#ifdef DEBUG_CLIP_RENDERING
				if (layer._isClipInverted)
					SaveRTImage(clipRTs._soloLayerRT, _appConfig->_appLocation + "04_soloLayerRT_layerDrawn.png");
#endif

				layer._clipRect.setTexture(&clipRTs._soloLayerRT.getTexture(), true);

				sf::RenderStates clipState2 = sf::RenderStates::Default;
				// Draw the layer RT onto the clip RT using the fancy new blend mode
				// This blend mode creates an intersection of the two alpha channels
				clipState2.blendMode = sf::BlendMode(sf::BlendMode::DstAlpha, sf::BlendMode::Zero, sf::BlendMode::Add,
					sf::BlendMode::DstAlpha, sf::BlendMode::Zero, sf::BlendMode::Add);

				clipRTs._clipRT.draw(layer._clipRect, clipState2);
				clipRTs._clipRT.display();

				// Draw the clip rect onto the actual window
				layer._clipRect.setTexture(&clipRTs._clipRT.getTexture(), true);

				sf::RenderStates RTState = sf::RenderStates::Default;
				RTState.blendMode = usingBlendmode;

				if (useBlendShader)
				{
					RTState.shader = _blendingShader.get();
					_blendingShader.setUniform("premult", blendModeNeedsPremult);
				}

				target->draw(layer._clipRect, RTState);
			}
		}
		else
		{
			for (auto& sp : layer._sprites)
			{
				sp.second->Tick();
			}
		}

		layer._oldVisible = visible;
	}


	// ------------------------------------- reset / ui loop ---------------------------------
	
	for (int l = _layers.size() - 1; l >= 0; l--)
	{
		LayerInfo& layer = _layers[l];

		layer.PostDraw();

		if (_uiConfig->_menuShowing && _uiConfig->_showLayerBounds)
		{
			bool visible = layer.EvaluateLayerVisibility();

			if (visible && layer._isFolder == false)
			{
				// Draw sprite borders

				bool layerHovered = false;
				for (auto& hl : _hoveredLayers)
					if (hl == layer._id)
					{
						layerHovered = true;
						break;
					}

				const auto& theme = _uiConfig->_themes[_uiConfig->_theme];

				sf::Vector2f origin = layer._activeSprite->getOrigin();
				sf::Vector2f pos = layer._activeSprite->getPosition();
				sf::Vector2f scale = layer._activeSprite->getScale();
				sf::Vector2f size = layer._activeSprite->Size();
				float rot = layer._activeSprite->getRotation();

				sf::Vector2f boxSize = { size.x * scale.x, size.y * scale.y };
				sf::Vector2f boxOrigin = { origin.x * scale.x, origin.y * scale.y };

				sf::Color brightColor = toSFColor(theme.second + ImVec4(0.2, 0.2, 0.2, 0.2));

				auto box = sf::RectangleShape(boxSize);
				box.setOrigin(boxOrigin);
				box.setPosition(pos);
				box.setRotation(rot);
				box.setOutlineColor(toSFColor(theme.first + ImVec4(0.2, 0.2, 0.2, 0.2)));
				box.setOutlineThickness((1.0f / _globalScale.x) * _appConfig->mainWindowScaling);
				sf::Color fill = brightColor;
				if (layerHovered && _uiConfig->_hilightHovered)
					fill.a = 40;
				else
					fill.a = 0;
				box.setFillColor(fill);

				float circleRadius = 3 * _appConfig->mainWindowScaling;
				if (layerHovered)
					circleRadius = 6 * _appConfig->mainWindowScaling;
				auto circle = sf::CircleShape(circleRadius, 8);
				circle.setPosition(pos);
				circle.setOrigin({ circleRadius ,circleRadius });
				circle.setFillColor(brightColor);
				circle.setOutlineColor(toSFColor(theme.first));
				circle.setOutlineThickness(2 * _appConfig->mainWindowScaling);

				circle.setScale({ 1.0f / _globalScale.x, 1.0f / _globalScale.y });

				sf::RenderStates state = sf::RenderStates::Default;

				state.transform.translate(_globalPos);
				state.transform.translate(0.5 * target->getSize().x, 0.5 * target->getSize().y);
				state.transform.scale(_globalScale * _appConfig->mainWindowScaling);
				state.transform.rotate(_globalRot);
				state.transform.translate(-0.5 * target->getSize().x, -0.5 * target->getSize().y);

				target->draw(box, state);
				target->draw(circle, state);

				float targetSize = 10 * _appConfig->mainWindowScaling;
				float targetLineW = 2 * _appConfig->mainWindowScaling;

				// Draw Crosshair for mouse tracking
				if (layerHovered && layer._trackingSettings != nullptr && layer._trackingType & LayerInfo::TRACKING_MOUSE)
				{
					auto targetColor = toSFColor(theme.second * 1.1 + ImVec4(0.2, 0.2, 0.2, 0.2));
					auto circle2 = sf::CircleShape(targetSize, 16);
					auto targetPos = layer._trackingSettings->_mouseNeutralPos - (layer._trackingSettings->_mouseNeutralFollowsWindow ? sf::Vector2f(0, 0) : (sf::Vector2f)_appConfig->_window.getPosition());
					circle2.setPosition(targetPos);
					circle2.setOrigin({ targetSize ,targetSize });
					circle2.setFillColor(sf::Color::Transparent);
					circle2.setOutlineColor(targetColor);
					circle2.setOutlineThickness(2 * _appConfig->mainWindowScaling);

					auto lineV = sf::RectangleShape({ targetSize * 2 ,targetLineW });
					lineV.setPosition(targetPos);
					lineV.setOrigin({ targetSize, targetLineW / 2 });
					lineV.setFillColor(targetColor);

					auto lineH = lineV;
					lineH.setSize({ targetLineW ,targetSize * 2 });
					lineH.setOrigin({ targetLineW / 2, targetSize });

					target->draw(lineH, sf::RenderStates::Default);
					target->draw(lineV, sf::RenderStates::Default);
					target->draw(circle2, sf::RenderStates::Default);

#ifdef _WIN32
					if (_appConfig->_mouseRelative && _appConfig->_mouseAPI == GamepadAPI::GAMEPAD_API_RAWINPUT)
					{
						// draw second target for simulated mouse
						targetPos = sf::Vector2f(GamePad::getMousePosition()) - (_globalTracking->_mouseNeutralFollowsWindow ? sf::Vector2f(0, 0) : (sf::Vector2f)_appConfig->_window.getPosition());
						circle2.setPosition(targetPos);
						lineV.setPosition(targetPos);
						lineH.setPosition(targetPos);

						auto targetColor = toSFColor(theme.first * 1.1 + ImVec4(0.2, 0.2, 0.2, 0.2));

						circle2.setOutlineColor(targetColor);
						lineV.setFillColor(targetColor);
						lineH.setFillColor(targetColor);

						target->draw(lineH, sf::RenderStates::Default);
						target->draw(lineV, sf::RenderStates::Default);
						target->draw(circle2, sf::RenderStates::Default);
					}
#endif
				}
			}
		}
	}

	_hoveredLayers.clear();
}

void LayerManager::DrawOldLayerSetUI()
{

	float uiScale = _appConfig->scalingFactor;

	if (ImGui::BeginTable("##layerInOut", 5, ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Text");
		ImGui::TableSetupColumn("LayerSetName");
		ImGui::TableSetupColumn("Browse", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Save", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Load", ImGuiTableColumnFlags_WidthFixed, uiScale * 80);
		ImGui::TableNextColumn();

		ImGui::AlignTextToFramePadding();
		ImGui::Text((LangStr("lm.LayerSet")+":").c_str());

		ImGui::TableNextColumn();

		char inputStr[MAX_PATH] = " ";
		fs::path appFolder = fs::absolute(_appConfig->_appLocation);
		fs::path relativeDir = fs::proximate(_loadedXMLAbsDirectory, appFolder);
		fs::path relativePath = _layerSetName;
		if (relativeDir != ".")
			relativePath = relativeDir.append(_layerSetName);
		ANSIToUTF8(relativePath.string()).copy(inputStr, MAX_PATH);

		ImGui::SetNextItemWidth(-1);
		if (ImGui::InputText("##layersXMLInput", inputStr, MAX_PATH, ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivatedAfterEdit())
		{
			fs::current_path(appFolder);

			fs::path xmlPath = fs::absolute(UTF8ToANSI(inputStr));
			if (xmlPath.extension().string() != ".xml")
				xmlPath.replace_extension(".xml");

			std::error_code ec;
			_loadedXMLExists = fs::exists(xmlPath, ec);

			_layerSetName = xmlPath.filename().replace_extension("").string();
			UpdateWindowTitle();

		}
		ToolTip(LangCStr("lm.LayerSetTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();

		_loadXMLOpen = ImGui::Button("...", { 30 * uiScale,ImGui::GetFrameHeight() });
		ToolTip(LangCStr("lm.MenuOpenTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();

		_saveXMLOpen = ImGui::Button(_loadedXMLExists ? LangCStr("common.Overwrite") : LangCStr("common.Save"), { uiScale * 80 , ImGui::GetFrameHeight() }) && !_loadedXMLRelPath.empty();
		if (_saveXMLOpen)
		{
			_fullLoadedXMLPath = fs::absolute(_loadedXMLAbsDirectory).append(_layerSetName).replace_extension(".xml").string();
			fs::path proximateXMLPath = fs::proximate(_fullLoadedXMLPath, appFolder);
			_loadedXMLRelDirectory = proximateXMLPath.parent_path().string();
			_loadedXMLRelPath = proximateXMLPath.replace_extension("").string();
		}
		ToolTip(LangCStr("lm.MenuSaveTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();

		if (_loadedXMLExists)
		{
			ImGui::PushID("loadXMLBtn"); {
				_reloadXMLOpen = ImGui::Button(LangCStr("common.Load"), { uiScale * 80 , ImGui::GetFrameHeight() });
			}ImGui::PopID();
		}
		ToolTip(LangCStr("lm.MenuLoadTT"), &_appConfig->_hoverTimer);
		ImGui::EndTable();
	}

	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, { 2,0 });
	if (ImGui::BeginTable("##layerControls", 4, ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextColumn();

		_newLayerOpen = ImGui::Button(LangCStr("lm.AddLayer"), { -1, ImGui::GetFrameHeight() });
		ToolTip(LangCStr("lm.AddLayerTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		_newFolderOpen = ImGui::Button(LangCStr("lm.AddFolder"), { -1, ImGui::GetFrameHeight() });
		ToolTip(LangCStr("lm.AddFolderTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		_clearLayersOpen = ImGui::Button(LangCStr("lm.RemoveLayers"), { -1, ImGui::GetFrameHeight() });
		ToolTip(LangCStr("lm.RemoveLayersTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		_editStatesOpen = ImGui::Button(LangCStr("lm.States"), { -1, ImGui::GetFrameHeight() });
		ToolTip(LangCStr("lm.EditStatesTT"), &_appConfig->_hoverTimer);

		ImGui::EndTable();
	}

	ImGui::PopStyleVar();
}

void LayerManager::UpdateWindowTitle()
{
	_appConfig->_lastLayerSet = _fullLoadedXMLPath;

	if (_appConfig->_nameWindowWithSet)
	{
		_appConfig->_nameLock.lock();
		{
			_appConfig->windowName = "RahiTuber - " + _layerSetName;
			_appConfig->_pendingNameChange = true;
			_appConfig->_pendingSpoutNameChange = true;

		}
		_appConfig->_nameLock.unlock();
	}
}

void LayerManager::CopyFileAndUpdatePath(std::string& filePath, std::filesystem::path targetFolder, std::filesystem::copy_options copyOpts)
{
	std::error_code ec;
	fs::path fsFilePath(filePath);
	if (filePath != "")
	{
		ResolveAbsolutePath(fsFilePath);

		fs::copy(fsFilePath, targetFolder, copyOpts, ec);
		filePath = targetFolder.append(fsFilePath.filename().string()).string();
	}
}

void LayerManager::ResolveAbsolutePath(std::filesystem::path& fsFilePath)
{
	if (fsFilePath.is_relative())
	{
		auto oldDir = fs::current_path();
		fs::path absFsFilePath;
		//should be relative to the original xml
		fs::current_path(_loadedXMLAbsDirectory);
		std::error_code ec;
		absFsFilePath = fs::absolute(fsFilePath, ec);
		std::error_code eec;
		bool found = fs::exists(absFsFilePath, eec);
		if (ec || !found)
		{
			// try relative to application instead
			fs::current_path(_appConfig->_appLocation);
			absFsFilePath = fs::absolute(fsFilePath, ec);
			found = fs::exists(absFsFilePath, eec);
		}
		if (!ec && found)
		{
			fsFilePath = absFsFilePath;
		}

		fs::current_path(oldDir);
	}
}

void LayerManager::DoMenuBarLogic()
{

	if (!_loadingFinished)
		return;

	//////////////////////////////// NEW ///////////////////////////////////

	fs::path appFolder = fs::absolute(_appConfig->_appLocation);

	ImGui::PushID("newXMLBtn"); {
		static imgui_ext::file_browser_modal newFolderSelect(LangCStr("files.NewLayers"));
		newFolderSelect._acceptedExt = { ".xml" };
		//_newXMLOpen = ImGui::Button("New", { -1, ImGui::GetFrameHeight() });

		bool showOpenWindow = _newXMLOpen;

		switch (ConfirmModal(LangCStr("lm.ConfirmNew1"), &_newXMLOpen, _newXMLOpen,
			LangCStr("lm.ConfirmNew2")))
		{
		case -1:
		case 0:
			showOpenWindow = false;
			break;
		case 1:
			showOpenWindow = true;
			break;
		}

		if (showOpenWindow)
			newFolderSelect.SetStartingDir(appFolder);
		if (newFolderSelect.render(showOpenWindow, _savingXMLPath, true))
		{
			ResetStates();
			_statesOrder.clear();
			_layers.clear();
			_states.clear();

			fs::path xmlPath = fs::absolute(_savingXMLPath);
			if (xmlPath.extension().string() != ".xml")
				xmlPath.replace_extension(".xml");

			SaveLayers(xmlPath.string());

			std::error_code ec;
			_loadedXMLExists = fs::exists(xmlPath, ec);
			_fullLoadedXMLPath = xmlPath.string();
			_loadedXMLAbsDirectory = xmlPath.parent_path().string();
			_layerSetName = xmlPath.filename().replace_extension("").string();
			fs::path proximateXMLPath = fs::proximate(xmlPath, appFolder);
			_loadedXMLRelPath = proximateXMLPath.replace_extension("").string();
			_loadedXMLRelDirectory = fs::proximate(_loadedXMLAbsDirectory, _appConfig->_appLocation).string();

			_newXMLOpen = false;

			UpdateWindowTitle();
		}
	}ImGui::PopID();

	//////////////////////////////// OPEN ///////////////////////////////////

	ImGui::PushID("openXMLBtn"); {
		static imgui_ext::file_browser_modal fileBrowserXML(LangCStr("files.LoadLayers"), &_mergingLayerSet);
		fileBrowserXML._acceptedExt = { ".xml" };
		//_loadXMLOpen = ImGui::Button("Open", { -1, ImGui::GetFrameHeight() });
		if (_loadXMLOpen)
		{
			_loadingBrowserPath = _fullLoadedXMLPath;
			fileBrowserXML.SetStartingDir(_lastSavedLocation);
		}
		if (fileBrowserXML.render(_loadXMLOpen, _loadingBrowserPath, false))
		{
			fs::path xmlPath = fs::absolute(_loadingBrowserPath);

			if (!_mergingLayerSet)
			{
				std::error_code ec;
				_loadedXMLExists = fs::exists(xmlPath, ec);
				_fullLoadedXMLPath = xmlPath.string();
				_loadedXMLAbsDirectory = xmlPath.parent_path().string();
				fs::path proximateXMLPath = fs::proximate(xmlPath, appFolder);
				_loadedXMLRelDirectory = proximateXMLPath.parent_path().string();
				_loadedXMLRelPath = proximateXMLPath.replace_extension("").string();
			}

			LoadLayers(xmlPath.string());

			UpdateWindowTitle();
		}
	}ImGui::PopID();

	//////////////////////////////// SAVE ///////////////////////////////////

	static imgui_ext::file_browser_modal folderSelect(LangCStr("files.SaveLayers"), nullptr, &_saveLayersPortable, &_optimisePortable);
	folderSelect._acceptedExt = { ".xml" };

	if (_makePortableOpen)
	{
		ImGui::OpenPopup(LangCStr("lm.MenuModel"));
		//_makePortableOpen = false;
		//_saveLayersPortable = false;
		//_copyImagesPortable = false;
	}

	if (ImGui::BeginPopupModal(LangCStr("lm.MenuModel")))
	{

		ImGui::SetWindowSize({ 400 * _appConfig->scalingFactor, -1.f });

		ImGui::SeparatorText(LangCStr("model.MakePortable"));

		std::string dirName = _appConfig->_savePortableRelativeToXML ? "" : LangCStr("model.RahiTuberDir1");
		std::string dirName2 = _appConfig->_savePortableRelativeToXML ? LangCStr("model.XMLDir") : LangCStr("model.RahiTuberDir2");


		if(_appConfig->_savePortableRelativeToXML)
			ImGui::TextWrapped(LangCStr("model.PortableTip1"));
		else
			ImGui::TextWrapped(LangCStr("model.PortableTip2"));

		if (ImGui::Button(LangCStr("model.PortableCopy"), { -1, ImGui::GetFrameHeight() }))
		{
			_saveAsXMLOpen = true;
			_saveLayersPortable = true;
			_copyImagesPortable = true;
			ImGui::CloseCurrentPopup();
		}
		ToolTip((LangStr("model.PortableTT1") +dirName+ LangStr("model.PortableTT2a")).c_str(), &_appConfig->_hoverTimer);

		if (LesserButton(LangCStr("model.PortableOnly"), { -1, ImGui::GetFrameHeight() }))
		{
			_saveAsXMLOpen = true;
			_saveLayersPortable = true;
			_copyImagesPortable = false;
			ImGui::CloseCurrentPopup();
		}
		ToolTip((LangStr("model.PortableTT1") + dirName + LangStr("model.PortableTT2b") + dirName2 + ".").c_str(), & _appConfig->_hoverTimer);

		ImGui::SeparatorText(LangCStr("model.OptPortable"));

		ImGui::TextWrapped(LangCStr("model.OptPortableTip"));

		ImGui::Checkbox(LangCStr("model.StorePivots"), &_storePreCropPivot);
		ToolTip(LangCStr("model.StorePivotsTT"), &_appConfig->_hoverTimer);

		if (ImGui::Button(LangCStr("model.Optimise"), { -1, ImGui::GetFrameHeight() }))
		{
			_saveAsXMLOpen = true;
			_saveLayersPortable = true;
			_copyImagesPortable = true;
			_optimisePortable = true;
		}

		ImGui::SeparatorText("");

		if (LesserButton(LangCStr("common.Cancel"), {-1, ImGui::GetFrameHeight()}))
		{
			_saveLayersPortable = false;
			_optimisePortable = false;
			_copyImagesPortable = false;
			ImGui::CloseCurrentPopup();
		}
		ToolTip(LangCStr("model.CancelTT"), &_appConfig->_hoverTimer);


		ImGui::EndPopup();
	}

	if (_saveXMLOpen)
	{
		if (SaveLayers(_savingXMLPath = _fullLoadedXMLPath))
			_loadedXMLExists = true;

		_saveXMLOpen = false;
	}

	if (_saveAsXMLOpen)
		folderSelect.SetStartingDir(_savingXMLPath = _fullLoadedXMLPath);
	if (_saveLayersPortable)
		folderSelect.SetStartingDir(fs::path(_appConfig->_appLocation).append(_layerSetName + (_optimisePortable ? "_OPT.xml" : ".xml")).string());
	if (folderSelect.render(_saveAsXMLOpen, _savingXMLPath, true))
	{
		fs::path xmlPath = fs::absolute(_savingXMLPath);

		auto oldLSName = _layerSetName;
		_layerSetName = xmlPath.filename().replace_extension("").string();

		if (xmlPath.extension().string() != ".xml")
			xmlPath.replace_extension(".xml");

		if (SaveLayers(xmlPath.string(), _saveLayersPortable, _copyImagesPortable, _optimisePortable))
		{
			std::error_code ec;
			_loadedXMLExists = fs::exists(xmlPath, ec);
			_fullLoadedXMLPath = xmlPath.string();
			_loadedXMLAbsDirectory = xmlPath.parent_path().string();
			fs::path proximateXMLPath = fs::proximate(xmlPath, appFolder);
			_loadedXMLRelDirectory = proximateXMLPath.parent_path().string();
			_loadedXMLRelPath = proximateXMLPath.replace_extension("").string();

			UpdateWindowTitle();
		}
		else
		{
			_layerSetName = oldLSName;
		}

		_saveLayersPortable = false;
		_copyImagesPortable = false;
		_optimisePortable = false;
	}

	//////////////////////////////// RELOAD ///////////////////////////////////

	if (ConfirmModal( LangStr("common.Reload") + " " + LangStr("lm.LayerSet"), &_reloadXMLOpen, _reloadXMLOpen,
		LangStr("lm.ConfirmReload")) == 1)
	{
		_reloadXMLOpen = false;
		if (_loadedXMLExists)
		{
			_mergingLayerSet = false;
			LoadLayers(_fullLoadedXMLPath);
		}
	}

	/////////////////////////////// LAYERS /////////////////////////////////////
	if (_newLayerOpen)
	{
		AddLayer();
		_newLayerOpen = false;
	}

	if (_newFolderOpen)
	{
		AddLayer(nullptr, true);
		_newFolderOpen = false;
	}

	if(ConfirmModal(LangCStr("lm.RemoveLayers"), &_clearLayersOpen, _clearLayersOpen, LangStr("lm.RemoveLayersTT")) == 1)
	{
		_layers.clear();
		_clearLayersOpen = false;
	}

	if (_editStatesOpen)
	{
		_statesMenuOpen = true;
		_editStatesOpen = false;
	}

	if (ConfirmModal(LangCStr("lm.RemoveStates"), &_clearStatesOpen, _clearStatesOpen, LangStr("lm.RemoveStatesTT")) == 1)
	{
		ResetStates();
		_states.clear();
	}
}

void LayerManager::DrawButtonsLayerSetUI()
{
	TextCentered(ANSIToUTF8(_layerSetName).c_str());
	float uiScale = _appConfig->scalingFactor;
	float btnSize = uiScale * 38;
	float separatorY = btnSize / 2 - uiScale * 5;
	sf::Color btnColor = toSFColor(ImGui::GetStyleColorVec4(ImGuiCol_Text));
	if (ImGui::BeginTable("##toolButtons", 11, ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableNextColumn();
		_newXMLOpen = ImGui::ImageButton("##newFile", *_newFileIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("common.New"), LangCStr("lm.MenuNewTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_loadXMLOpen = ImGui::ImageButton("##Open", *_openFileIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("common.Open"), LangCStr("lm.MenuOpenTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_saveXMLOpen = ImGui::ImageButton("##save", *_saveIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("common.Save"), LangCStr("lm.MenuSaveTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_saveAsXMLOpen = ImGui::ImageButton("##saveAs", *_saveAsIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("common.SaveAs"), LangCStr("lm.MenuSaveAsTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_makePortableOpen = ImGui::ImageButton("##makePortable", *_makePortableIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("lm.MenuModel"), LangCStr("lm.MenuModelTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_reloadXMLOpen = ImGui::ImageButton("##reload", *_reloadIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("common.Reload"), LangCStr("lm.MenuReloadTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		ImGui::SetCursorPosY(ImGui::GetCursorPosY() + separatorY);
		ImGui::Text("|");

		ImGui::TableNextColumn();
		_newLayerOpen = ImGui::ImageButton("##newLayer", *_newLayerIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("lm.AddLayer"), LangCStr("lm.AddLayerTT"), &_appConfig->_hoverTimer);
		ImGui::TableNextColumn();
		_newFolderOpen = ImGui::ImageButton("##newFolder", *_newFolderIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("lm.AddFolder"), LangCStr("lm.AddFolderTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		ImGui::SetCursorPosY(ImGui::GetCursorPosY() + separatorY);
		ImGui::Text("|");

		ImGui::TableNextColumn();
		_editStatesOpen = ImGui::ImageButton("##states", *_statesIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor);
		ToolTip(LangCStr("lm.States"), LangCStr("lm.EditStatesTT"), &_appConfig->_hoverTimer);

		ImGui::EndTable();
	}
}

void LayerManager::DrawGUI(ImGuiStyle& style, float maxHeight)
{
	float topBarBegin = ImGui::GetCursorPosY();

	ImGui::PushID("layermanager"); {

		float frameW = ImGui::GetWindowWidth();

		ResetMenuBarFlags();

		ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, { 2,0 });
		if (_uiConfig->_layersUIType == _uiConfig->LayersUI_Old)
			DrawOldLayerSetUI();
		else if (_uiConfig->_layersUIType == _uiConfig->LayersUI_Menus)
			DrawMenusLayerSetUI();
		else
			DrawButtonsLayerSetUI();

		DoMenuBarLogic();

		ImGui::PopStyleVar();

		if (_errorMessage.empty() == false)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0, 0.0, 0.0, 1.0));
			ImGui::TextWrapped(ANSIToUTF8(_errorMessage).c_str());
			ImGui::PopStyleColor();
		}

		ImGui::PushID("statesPopup"); {
			DrawStatesGUI();
		}ImGui::PopID();

		ImGui::Separator();

		if(ImGui::BeginTable("canvastagsheaders", 2, ImGuiTableFlags_SizingStretchSame))
		{
			ImGui::TableNextColumn();

			ImGui::SetNextItemOpen(_canvasBarOpen);
			_canvasBarOpen = ImGui::CollapsingHeader(LangCStr("lm.Canvas"), ImGuiTreeNodeFlags_FramePadding);
			ToolTip(LangCStr("lm.CanvasTT"), &_appConfig->_hoverTimer);

			ImGui::TableNextColumn();

			ImGui::SetNextItemOpen(_tagsBarOpen);
			_tagsBarOpen = ImGui::CollapsingHeader(LangCStr("lm.TagFilters"), ImGuiTreeNodeFlags_FramePadding);
			ToolTip(LangCStr("lm.TagFiltersTT"), &_appConfig->_hoverTimer);

			ImGui::EndTable();
		}

		if (_canvasBarOpen && _tagsBarOpen)
		{
			if (!_tagsBarWasOpen)
				_canvasBarOpen = false;

			if (!_canvasBarWasOpen)
				_tagsBarOpen = false;
		}

		_tagsBarWasOpen = _tagsBarOpen;
		_canvasBarWasOpen = _canvasBarOpen;

		if (_tagsBarOpen)
		{
			if (_tagList.size() == 0)
			{
				ImGui::NewLine();
				ImGui::TextWrapped(LangCStr("lm.NoTags"));
				ImGui::NewLine();
			}
			else if (ImGui::BeginTable("tagSettings", 4, ImGuiTableFlags_BordersV | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, { 0.0f, ImGui::GetFrameHeight()*6.f }))
			{
				ImGui::TableSetupColumn(LangCStr("lm.TagName"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthStretch);

				ImGui::TableSetupColumn(LangCStr("lm.Visible"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
				ImGui::TableSetupColumn(LangCStr("lm.Filter"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
				ImGui::TableSetupColumn(LangCStr("common.Delete"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);

				sf::Vector2f headerBtnSize = { ImGui::GetFrameHeight() - 2, ImGui::GetFrameHeight() - 2 };
				auto btnColor = toSFColor(style.Colors[ImGuiCol_Text]);

				int layerIdx = 0;
				for (auto& t : _tagList)
				{
					ImGui::PushID(t.first.c_str()); {

						ImGui::TableNextColumn();

						ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_BorderShadow);

						ImGui::AlignTextToFramePadding();
						ImGui::Text(ANSIToUTF8(t.first).c_str());

						ImGui::TableNextColumn();
							
						ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0.5));
						if (ImGui::ImageButton("visible", t.second ? *_eyeOpenIcon : *_eyeClosedIcon, headerBtnSize, sf::Color::Transparent, btnColor))
						{
							t.second = !t.second;
							_tagDefaults[t.first] = t.second;
						}

						ImGui::TableNextColumn();

						if (ImGui::ImageButton("filter", _tagFilters[t.first] ? *_filterOnIcon : *_filterOffIcon, headerBtnSize, sf::Color::Transparent, btnColor))
						{
							_tagFilters[t.first] = !_tagFilters[t.first];
						}

						ImGui::TableNextColumn();

						if (ImGui::ImageButton("delete", *_delIcon, headerBtnSize, sf::Color::Transparent, btnColor))
						{
							deleteTag = t.first;
							_tagDeleteOpen = true;
						}
						ImGui::PopStyleColor();

					}ImGui::PopID();

					ImGui::TableNextRow();
				}

				if (ConfirmModal(LangCStr("lm.DeleteTag"), nullptr, _tagDeleteOpen, LangCStr("lm.DeleteTagMsg1") + deleteTag + LangCStr("lm.DeleteTagMsg2")) == 1)
				{
					_tagList.erase(deleteTag);

					for (auto& l : _layers)
						l._tags.erase(deleteTag);

					for (auto& st : _states)
						st._tagStates.erase(deleteTag);
				}

				ImGui::EndTable();
			}
		}

		if (_canvasBarOpen && !_tagsBarOpen)
		{
			ToolTip(LangCStr("lm.CanvasTT"), &_appConfig->_hoverTimer);

			DrawCanvasPresetGUI();

			ImGui::PushStyleColor(ImGuiCol_Separator, style.Colors[ImGuiCol_TextDisabled]);
			ImGui::Separator();
			ImGui::PopStyleColor();

			AddResetButton("pos", _globalPos, sf::Vector2f(0.0, 0.0), _appConfig, &style);
			float pos[2] = { _globalPos.x, _globalPos.y };
			if (Float2SliderDrag(LangCStr("lm.Position", true), pos, -1000.0, 1000.f, "%.0f", 0, _uiConfig->_numberEditType))
			{
				_globalPos.x = pos[0];
				_globalPos.y = pos[1];
			}
			ToolTip(LangCStr("lm.CPosTT"), &_appConfig->_hoverTimer, true);

			AddResetButton("rot", _globalRot, 0.f, _appConfig, &style);
			FloatSliderDrag(LangCStr("lm.Rotation", true), &_globalRot, -180.f, 180.f, "%.1f deg", 0, _uiConfig->_numberEditType);
			ToolTip(LangCStr("lm.CRotTT"), &_appConfig->_hoverTimer, true);

			AddResetButton("scale", _globalScale, sf::Vector2f(1.0, 1.0), _appConfig, &style);
			float scale[2] = { _globalScale.x, _globalScale.y };
			if (Float2SliderDrag(LangCStr("lm.Scale", true), scale, 0.0, 5.f, "%.2f", 0, _uiConfig->_numberEditType))
			{
				if (!_globalKeepAspect)
				{
					_globalScale.x = scale[0];
					_globalScale.y = scale[1];
				}
				else if (scale[0] != _globalScale.x)
				{
					_globalScale = { scale[0] , scale[0] };
				}
				else if (scale[1] != _globalScale.y)
				{
					_globalScale = { scale[1] , scale[1] };
				}
                _globalScale = Max(_globalScale, sf::Vector2f(0.0001f,0.0001f));
			}
			ToolTip(LangCStr("lm.CScaleTT"), &_appConfig->_hoverTimer, true);

			ImGui::Checkbox(LangCStr("lm.Constrain"), &_globalKeepAspect);
			ToolTip(LangCStr("lm.ConstrainTT"), &_appConfig->_hoverTimer);
		}

		ImGui::Separator();

		if (_loadingFinished == false)
		{
			DrawLoadingMessage();
		}
		else
		{
			float topBarHeight = ImGui::GetCursorPosY() - topBarBegin;

			ImGui::BeginChild(ImGuiID(10001), ImVec2(-1, (maxHeight - topBarHeight)), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);

			bool outOfFocus = !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootWindow | ImGuiFocusedFlags_NoPopupHierarchy);

			ImVec2 resetPos = ImGui::GetCursorPos();

			int hoveredLayer = GetLayerUnderCursor(_layerDragPos.x, _layerDragPos.y);
			bool skipFolder = false;
			if (hoveredLayer == -2)
			{
				hoveredLayer = 0;
				skipFolder = true;
			}
			if (hoveredLayer == -3)
			{
				hoveredLayer = _layers.size() - 1;
				skipFolder = true;
			}

			if (_dragActive)
			{
				ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
				ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
				ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));

				if (hoveredLayer != _draggedLayer && hoveredLayer != -1 && _draggedLayer >= 0)
				{
					LayerInfo& layerBelowInsert = _layers[hoveredLayer];

					bool folderIntoFolder = _layers[_draggedLayer]._isFolder && (layerBelowInsert._isFolder || layerBelowInsert._inFolder != "");

					if ((layerBelowInsert._isFolder == false || skipFolder) && !folderIntoFolder)
					{
						sf::Vector2f linePos = layerBelowInsert._lastHeaderPos;

						if (hoveredLayer > _draggedLayer)
							linePos.y += layerBelowInsert._lastHeaderSize.y;
						else
							linePos.y -= 1;

						sf::Vector2f linePos2 = linePos;
						linePos2.x += layerBelowInsert._lastHeaderSize.x;

						ImVec4 lineCol = ImGui::GetStyleColorVec4(ImGuiCol_Text);
						ImGui::DrawLine(linePos, linePos2, toSFColor(lineCol), 2);
					}
				}

				ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2);
			}

			bool anyfiltered = false;
			for (auto& t : _tagFilters)
				anyfiltered |= t.second;

			for (int l = 0; l < _layers.size(); l++)
			{
				auto& layer = _layers[l];
				layer._pLayerMan = this;

				if (layer._inFolder == "")
				{
					layer._lastHeaderPos = { -1,-1 };
					layer._lastHeaderScreenPos = { -1,-1 };
					layer._lastHeaderSize = { 0,0 };

					bool filtered = false;
					if (anyfiltered)
					{
						filtered = true;
						for (auto& t : layer._tags)
							if (_tagFilters[t] == true)
								filtered = false;

						//continue showing if it's a folder containing filtered tags
						if (filtered && layer._isFolder)
						{
							for (auto& l : layer._folderContents)
							{
								for (auto& t : GetLayer(l)->_tags)
									if (_tagFilters[t] == true)
										filtered = false;
							}
						}
					}



					if (filtered) // skip if filtered away.
						continue;

					if (!layer.DrawGUI(style, l))
						break;
				}

			}

			if (_dragActive)
			{
				ImGui::PopStyleColor(3);

				if (hoveredLayer != _draggedLayer && hoveredLayer != -1 && _draggedLayer >= 0)
				{
					LayerInfo& layerBelowInsert = _layers[hoveredLayer];

					if (!skipFolder && layerBelowInsert._isFolder == true && !_layers[_draggedLayer]._isFolder)
					{
						ImGui::SetCursorPos(resetPos);
						sf::Vector2f linePos = layerBelowInsert._lastHeaderPos;
						linePos.y -= 1;

						ImVec4 lineCol = ImGui::GetStyleColorVec4(ImGuiCol_Text);
						lineCol.w = 0.5;
						sf::FloatRect hilightRect(linePos, layerBelowInsert._lastHeaderSize);
						ImGui::DrawRectFilled(hilightRect, toSFColor(lineCol), 2);
					}
				}
			}

			ImGui::EndChild();
		}

	}ImGui::PopID();

	_maxCursorDragY = ImGui::GetCursorScreenPos().y;

	if (_dragActive && _draggedLayer != -1 && _layers.size() > _draggedLayer && ImGui::BeginTooltip())
	{
		ImGui::Text(_layers[_draggedLayer]._name.c_str());
		ImGui::EndTooltip();
	}

}

void LayerManager::ResetMenuBarFlags()
{
	_loadXMLOpen = false;
	_saveXMLOpen = false;
	_saveAsXMLOpen = false;
	_newXMLOpen = false;
	_reloadXMLOpen = false;
	_makePortableOpen = false;
	_newLayerOpen = false;
	_newFolderOpen = false;
	_clearLayersOpen = false;
	_editStatesOpen = false;
	_clearStatesOpen = false;
}

void LayerManager::DrawLoadingMessage()
{
	if (_loadingPath != "")
	{
		ImGui::AlignTextToFramePadding();
		std::string txt = LangStr("common.Loading") + " " + _loadingProgress + "...";
		TextCentered(ANSIToUTF8(txt).c_str());
	}
}

void LayerManager::DrawCanvasPresetGUI()
{
	ImGuiID presetPopupID = ImGui::GetID(LangCStr("lm.CEditPreset"));

	if (ImGui::BeginTable("PresetsTable", 5, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadInnerX))
	{
		sf::Color btnColor = toSFColor(ImGui::GetStyleColorVec4(ImGuiCol_Text));
		float btnSize = ImGui::GetFrameHeight() - 2;
		ImGui::TableNextColumn();

		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1, 1 });

		if (ImGui::ImageButton("##NewPreset", *_plusIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor))
		{
			_globalPresets.push_back(GlobalPreset());
			_currentGlobalPreset = _globalPresets.size() - 1;
			if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
			{
				_canvasPresetMenuOpen = true;
				ImGui::OpenPopup(presetPopupID);
			}
		}
		ToolTip(LangCStr("common.New"), LangCStr("common.CNewPresetTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		//ImGui::SameLine(btnSize*0.6);

		if (ImGui::ImageButton("##RenamePreset", *_editIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor))
		{
			if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
			{
				_canvasPresetMenuOpen = true;
				ImGui::OpenPopup(presetPopupID);
			}
		}
		ToolTip(LangCStr("common.Rename"), LangCStr("common.CRenamePresetTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		//ImGui::SameLine(btnSize * 0.6);

		if (ImGui::ImageButton("##SavePreset", *_saveIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, btnColor))
		{
			if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
			{
				GlobalPreset& thisPreset = _globalPresets[_currentGlobalPreset];
				thisPreset._scale = _globalScale;
				thisPreset._pos = _globalPos;
				thisPreset._rot = _globalRot;
			}
		}
		ToolTip(LangCStr("common.Save"), LangCStr("common.CSavePresetTT"), &_appConfig->_hoverTimer);

		ImGui::TableNextColumn();
		//ImGui::SameLine(btnSize * 0.6);

		ImVec4 delCol = PushDeleteStyle();
		if (ImGui::ImageButton("##DeletePreset", *_delIcon, sf::Vector2f(btnSize, btnSize), sf::Color::Transparent, toSFColor(delCol)))
		{
			if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
				_globalPresets.erase(_globalPresets.begin() + _currentGlobalPreset);
		}
		PopDeleteStyle();
		ToolTip(LangCStr("common.Delete"), LangCStr("common.CDeletePresetTT"), &_appConfig->_hoverTimer);

		ImGui::PopStyleVar();

		ImGui::TableNextColumn();
		//ImGui::SameLine(btnSize * 0.6);

		std::string presetName = LangCStr("common.None");
		if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
		{
			presetName = _globalPresets[_currentGlobalPreset]._name;
		}
		if (ImGui::BeginCombo(LangCStr("common.Preset", true), presetName.c_str()))
		{
			for (int gp = 0; gp < _globalPresets.size(); gp++)
			{
				GlobalPreset& thisPreset = _globalPresets[gp];
				if (ImGui::Selectable(thisPreset._name.c_str(), gp == _currentGlobalPreset))
				{
					_currentGlobalPreset = gp;
					_globalScale = thisPreset._scale;
					_globalPos = thisPreset._pos;
					_globalRot = thisPreset._rot;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::EndTable();
	}

	ImGui::SetNextWindowSize({ ImGui::GetFrameHeight() * 10, ImGui::GetFrameHeight() * 4 }, ImGuiCond_Appearing);
	if (ImGui::BeginPopupModal(LangCStr("lm.CEditPreset"), &_canvasPresetMenuOpen))
	{
		if (_currentGlobalPreset != -1 && _currentGlobalPreset < _globalPresets.size())
		{
			GlobalPreset& thisPreset = _globalPresets[_currentGlobalPreset];

			char inputStr[32] = " ";
			ANSIToUTF8(thisPreset._name).copy(inputStr, 32);

			if (_canvasPresetMenuFirstOpen)
				ImGui::SetKeyboardFocusHere();

			_canvasPresetMenuFirstOpen = false;

			bool edited = false;
			if (ImGui::InputText("##renamebox", inputStr, 32, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue))
			{
				edited = true;
			}
			thisPreset._name = UTF8ToANSI(inputStr);
			ImGui::SameLine();

			bool saved = ImGui::Button(LangCStr("common.Save"));
			if (saved || edited)
			{
				_canvasPresetMenuOpen = false;
				ImGui::CloseCurrentPopup();
				_canvasPresetMenuFirstOpen = true;
			}
		}

		ImGui::EndPopup();
	}
}

void LayerManager::DrawMenusLayerSetUI()
{
	TextCentered(ANSIToUTF8(_layerSetName).c_str());
	if (ImGui::BeginTable("##layerInOutNew", 3, ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##FileMenu", LangCStr("lm.File"), ImGuiComboFlags_NoArrowButton))
		{
			_newXMLOpen = ImGui::Selectable(LangCStr("common.New", true));
			ToolTip(LangCStr("lm.MenuNewTT"), &_appConfig->_hoverTimer);

			_loadXMLOpen = ImGui::Selectable(LangCStr("common.Open", true));
			ToolTip(LangCStr("lm.MenuOpenTT"), &_appConfig->_hoverTimer);

			_saveXMLOpen = ImGui::Selectable(LangCStr("common.Save", true));
			ToolTip(LangCStr("lm.MenuSaveTT"), &_appConfig->_hoverTimer);

			_saveAsXMLOpen = ImGui::Selectable(LangCStr("common.SaveAs", true));
			ToolTip(LangCStr("lm.MenuSaveAsTT"), &_appConfig->_hoverTimer);

			_makePortableOpen = ImGui::Selectable(LangCStr("lm.MenuModel", true));
			ToolTip(LangCStr("lm.MenuModelTT"), &_appConfig->_hoverTimer);

			_reloadXMLOpen = ImGui::Selectable(LangCStr("common.Reload", true));
			ToolTip(LangCStr("lm.MenuReloadTT"), &_appConfig->_hoverTimer);

			ImGui::EndCombo();
		}

		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##LayersMenu", LangCStr("lm.Layers"), ImGuiComboFlags_NoArrowButton))
		{
			_newLayerOpen = ImGui::Selectable(LangCStr("lm.AddLayer", true));
			ToolTip(LangCStr("lm.AddLayerTT"), &_appConfig->_hoverTimer);

			_newFolderOpen = ImGui::Selectable(LangCStr("lm.AddFolder", true));
			ToolTip(LangCStr("lm.AddFolderTT"), &_appConfig->_hoverTimer);

			_clearLayersOpen = ImGui::Selectable(LangCStr("lm.RemoveLayers", true));
			ToolTip(LangCStr("lm.RemoveLayersTT"), &_appConfig->_hoverTimer);

			ImGui::EndCombo();
		}

		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##StatesMenu", LangCStr("lm.States"), ImGuiComboFlags_NoArrowButton))
		{
			_editStatesOpen = ImGui::Selectable(LangCStr("lm.EditStates", true));
			ToolTip(LangCStr("lm.EditStatesTT"), &_appConfig->_hoverTimer);

			_clearStatesOpen = ImGui::Selectable(LangCStr("lm.RemoveStates", true));
			ToolTip(LangCStr("lm.RemoveStatesTT"), &_appConfig->_hoverTimer);

			ImGui::EndCombo();
		}

		ImGui::EndTable();
	}
}

LayerManager::LayerInfo* LayerManager::AddLayer(const LayerInfo* toCopy, bool isFolder, int insertPosition)
{
	_errorMessage = "";

	LayerInfo newLayer = LayerInfo();

	LayerInfo* layer = nullptr;

	int layerPosition = 0;

	if (toCopy != nullptr)
	{
		newLayer = LayerInfo(*toCopy);
		newLayer._name += LangCStr("common.CopySuffix");

		for (int sp = SP_IDLE; sp < SP_END; sp++)
		{
			if(toCopy->_sprites.count((SpriteType)sp) > 0)
				newLayer._sprites[(SpriteType)sp] = toCopy->_sprites.at((SpriteType)sp).Copy();
		}

		newLayer._uniqueTracking.reset();
		newLayer._uniqueTrackingMotion.reset();

		newLayer._uniqueTracking = std::make_shared<LayerInfo::TrackingSettings>();
		newLayer._uniqueTrackingMotion = std::make_shared<LayerInfo::TrackingMotion>();

		*(newLayer._uniqueTracking.get()) = *(toCopy->_uniqueTracking.get());
		*(newLayer._uniqueTrackingMotion.get()) = *(toCopy->_uniqueTrackingMotion.get());

		newLayer.SyncAnims(newLayer._animsSynced);

		int idx = 0;
		if (insertPosition == -1)
		{
			for (auto lit = _layers.begin(); lit < _layers.end(); lit++, idx++)
			{
				if (&(*lit) == toCopy)
				{
					_layers.insert(lit, std::move(newLayer));
					layer = &_layers[idx];
					layerPosition = idx;
					break;
				}
			}
		}
		else if (insertPosition >= 0)
		{
			if (insertPosition < _layers.size())
			{
				_layers.insert(_layers.begin() + insertPosition, std::move(newLayer));
				layer = &_layers[insertPosition];
				layerPosition = insertPosition;
			}
			else
			{
				_layers.insert(_layers.end(), std::move(newLayer));
				layer = &_layers.back();
				layerPosition = _layers.size() - 1;
			}
		}
	}
	else
	{
		_layers.insert(_layers.begin(), std::move(newLayer));
		layer = &_layers[0];

		layerPosition = 0;

		layer->_isFolder = isFolder;
		if (layer->_isFolder)
			layer->_name = LangCStr("lm.NewFolder");
		else
			layer->_name = LangCStr("lm.Layer");

		layer->_uniqueTracking = std::make_shared<LayerInfo::TrackingSettings>();
		layer->_uniqueTrackingMotion = std::make_shared<LayerInfo::TrackingMotion>();
	}

	std::string guid;

	GenerateGuid(guid);

	layer->_blinkTimer.restart();
	layer->_isBlinking = false;
	layer->_blinkVarDelay = GetRandom11() * layer->_blinkVariation;
	layer->_pLayerMan = this;
	layer->_id = guid;

	if (layer->_useGlobalTracking)
		layer->_trackingSettings = _globalTracking.get();
	else
		layer->_trackingSettings = layer->_uniqueTracking.get();

	if (layer->_useGlobalTracking)
		layer->_trackingMotion = _globalTrackingMotion.get();
	else
		layer->_trackingMotion = layer->_uniqueTrackingMotion.get();

	if(_appConfig->_unloadTimeoutEnabled)
		layer->SetUnloadingTimer(_appConfig->_unloadTimeout);
	else
		layer->SetUnloadingTimer(0);

	int childPosition = layerPosition + 1;
	for (auto& id : _layers[layerPosition]._folderContents)
	{
		LayerInfo* origChild = GetLayer(id);
		if (origChild != nullptr)
		{
			// remove the original child from its folder temporarily, so this duplicate doesn't get added to the original
			std::string origInFolder = origChild->_inFolder;
			origChild->_inFolder = "";

			LayerInfo* child = AddLayer(origChild, false, childPosition);

			// put the original back in its folder
			origChild = GetLayer(id);
			origChild->_inFolder = origInFolder;

			// add the new copy to this new folder
			child->_inFolder = guid;
			id = child->_id;
			childPosition++;
		}
	}

	//reassign since things probably got moved
	layer = &_layers[layerPosition];

	if (layer->_inFolder != "")
	{
		int folderIdx = 0;
		LayerInfo* folder = GetLayer(layer->_inFolder, &folderIdx);
		if (folder != nullptr)
		{
			folder->_folderContents.push_back(layer->_id);
			//MoveLayerTo(layerPosition, folderIdx + 1);

			std::sort(folder->_folderContents.begin(), folder->_folderContents.end(), [&](const std::string& a, const std::string& b) {
				for (LayerInfo& l : _layers)
				{
					if (l._id == a)
						return true;
					if (l._id == b)
						return false;
				}
				return false;
				});
		}
	}

	if (_appConfig->_createMinimalLayers == false && toCopy == nullptr)
	{
		layer->_useBlinkFrame = true;
		layer->_idleMotionEnabled = true;
		layer->_swapWhenTalking = true;
		layer->_bounceType = LayerInfo::BounceLoudness;
	}

	return layer;
}

void LayerManager::GenerateGuid(std::string& guid)
{
#ifdef _WIN32
	UUID uuid = { 0 };

	// Create uuid or load from a string by UuidFromString() function
	::UuidCreate(&uuid);

	// If you want to convert uuid to string, use UuidToString() function
	RPC_CSTR szUuid = NULL;
	if (::UuidToStringA(&uuid, &szUuid) == RPC_S_OK)
	{
		guid = (char*)szUuid;
		::RpcStringFreeA(&szUuid);
	}
#else
	// Generate a UUID
	guid.resize(60, ' ');

	sprintf(guid.data(), "%x%x-%x-%x-%x-%x%x%x",
		rand(), rand(),                 // Generates a 64-bit Hex number
		rand(),                         // Generates a 32-bit Hex number
		((rand() & 0x0fff) | 0x4000),   // Generates a 32-bit Hex number of the form 4xxx (4 indicates the UUID version)
		rand() % 0x3fff + 0x8000,       // Generates a 32-bit Hex number in the range [0x8000, 0xbfff]
		rand(), rand(), rand());

#endif
}

void LayerManager::RemoveLayer(int toRemove)
{
	if (toRemove < 0 || toRemove >= _layers.size())
		return;

	if (_layers[toRemove]._isFolder)
	{
		for (std::string& id : _layers[toRemove]._folderContents)
		{
			LayerInfo* lyr = GetLayer(id);
			if (lyr)
				lyr->_inFolder = "";
		}
	}

	if (_clipRenderTextures.count(_layers[toRemove]._id))
		_clipRenderTextures.erase(_layers[toRemove]._id);

	_layers.erase(_layers.begin() + toRemove);
}

void LayerManager::MoveLayerTo(int toMove, int position, bool skipFolders)
{
	if (toMove < 0)
		return;

	if (toMove >= _layers.size())
		return;

	if (position < 0)
		position = 0;

	if (position > _layers.size() - 1)
		position = _layers.size() - 1;

	if (toMove == position && skipFolders == false)
		return;

	LayerInfo& origLayer = _layers[toMove];
	LayerInfo& targetLayer = _layers[position];

	std::string origID = origLayer._id;
	std::string targetID = targetLayer._id;

	if (origID == targetID)
	{
		if (skipFolders)
		{
			if (origLayer._inFolder != "")
			{
				LayerInfo* origFolder = GetLayer(origLayer._inFolder);
				for (int c = 0; c < origFolder->_folderContents.size(); c++)
				{
					if (origFolder->_folderContents[c] == origID)
					{
						origFolder->_folderContents.erase(origFolder->_folderContents.begin() + c);
						origLayer._inFolder = "";
						break;
					}
				}
			}

		}
		return;
	}


	int down = 0;
	if (position > toMove)
		down = 1;

	if (origLayer._inFolder != "")
	{
		LayerInfo* origFolder = GetLayer(origLayer._inFolder);
		if (origFolder)
		{
			// remove it from its original folder for now
			for (int c = 0; c < origFolder->_folderContents.size(); c++)
			{
				LayerInfo* child = GetLayer(origFolder->_folderContents[c]);
				if (child != nullptr && child->_id == origID)
				{
					origFolder->_folderContents.erase(origFolder->_folderContents.begin() + c);
					origLayer._inFolder = "";
					break;
				}
			}
		}
	}

	if (targetLayer._isFolder && skipFolders == false)
	{
		if (origLayer._isFolder)
			return;

		targetLayer._folderContents.push_back(origID);
		origLayer._inFolder = targetID;

		// invalidate the layer's header positions until it next gets drawn - to stop it being picked up by the drag/drop
		origLayer._lastHeaderPos = { -1,-1 };
		origLayer._lastHeaderScreenPos = { -1,-1 };
		origLayer._lastHeaderSize = { 0,0 };

		LayerInfo copy = _layers[toMove];
		RemoveLayer(toMove);

		// move the layer to be 1 below the folder layer in the main list
		int targetPosition = toMove;
		for (int l = 0; l < _layers.size(); l++)
		{
			LayerInfo* lyr = &_layers[l];
			if (lyr->_id == targetID)
			{
				targetPosition = l + 1;
				break;
			}
		}

		if (targetPosition < _layers.size())
			_layers.insert(_layers.begin() + targetPosition, copy);
		else
			_layers.push_back(copy);

		//re-find the target folder since it probably moved
		LayerInfo* targetLayer2 = GetLayer(targetID);

		std::sort(targetLayer2->_folderContents.begin(), targetLayer2->_folderContents.end(), [&](const std::string& a, const std::string& b) {
			for (LayerInfo& l : _layers)
			{
				if (l._id == a)
					return true;
				if (l._id == b)
					return false;
			}
			return false;
			});
	}
	else if (targetLayer._inFolder != "" && skipFolders == false)
	{
		if (origLayer._isFolder)
			return;

		LayerInfo* targetFolder = GetLayer(targetLayer._inFolder);

		if (origID == targetFolder->_id)
			return;

		//insert the id in the folder
		targetFolder->_folderContents.push_back(origLayer._id);
		std::string targFolderID = targetFolder->_id;
		origLayer._inFolder = targFolderID;

		LayerInfo copy = _layers[toMove];
		RemoveLayer(toMove);

		// move the layer to be 1 below the target layer in the main list
		int targetPosition = toMove;
		for (int c = 0; c < _layers.size(); c++)
		{
			LayerInfo* child = &_layers[c];
			if (child->_id == targetID)
			{
				targetPosition = c + down;
				break;
			}
		}

		_layers.insert(_layers.begin() + targetPosition, copy);

		//re-find the target folder since it probably moved
		LayerInfo* targetLayer2 = GetLayer(targFolderID);

		std::sort(targetLayer2->_folderContents.begin(), targetLayer2->_folderContents.end(), [&](const std::string& a, const std::string& b) {
			for (LayerInfo& l : _layers)
			{
				if (l._id == a)
					return true;
				if (l._id == b)
					return false;
			}
			return false;
			});
	}
	else
	{

		std::vector<std::pair<int, LayerInfo>> listToMove;
		listToMove.push_back({ toMove, _layers[toMove] });
		if (origLayer._isFolder)
		{
			for (std::string& child : origLayer._folderContents)
			{
				int childIdx = 0;
				LayerInfo* childLyr = GetLayer(child, &childIdx);
				if (childLyr != nullptr)
					listToMove.push_back({ childIdx , *childLyr });
			}
		}

		//remove in reverse to preserve order
		for (int r = listToMove.size() - 1; r > -1; r--)
		{
			RemoveLayer(listToMove[r].first);
		}

		//re-find the target folder since it probably moved
		int targetPosition = position;
		LayerInfo* targetLayer2 = GetLayer(targetID, &targetPosition);

		LayerInfo* movedPastFolder = nullptr;
		if (targetLayer2->_isFolder)
			movedPastFolder = targetLayer2;
		else if (targetLayer2->_inFolder != "")
			movedPastFolder = GetLayer(targetLayer2->_inFolder);

		if (movedPastFolder != nullptr && down != 0)
		{
			for (std::string& id : movedPastFolder->_folderContents)
			{
				int layerIdx = 0;
				GetLayer(id, &layerIdx);
				targetPosition = Max(targetPosition, layerIdx);
			}
		}

		for (int r = 0; r < listToMove.size(); r++)
		{
			_layers.insert(_layers.begin() + targetPosition + r + down, listToMove[r].second);
		}


	}
}

bool LayerManager::HandleLayerDrag(float mouseX, float mouseY, bool mousePressed)
{
	if (IsLoading())
		return false;

	bool anyLayerPopupOpen = false;
	for (auto& l : _layers)
		if (l.AnyPopupOpen())
			anyLayerPopupOpen = true;

	if (_statesMenuOpen || _loadXMLOpen || _outOfFocus || anyLayerPopupOpen || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
	{
		_draggedLayer = -1;
		_dragActive = false;
		return false;
	}

	//for (LayerInfo& l : _layers)
	//{
	//	if (l.AnyPopupOpen())
	//		return false;
	//}

	int hoveredLayer = GetLayerUnderCursor(mouseX, mouseY);

	bool useInput = false;

	if (mousePressed == false)
	{
		_layerDragTimer.restart();

		// Drop the layer if active
		if (_dragActive == true)
		{
			if (hoveredLayer != -1)
			{
				if (hoveredLayer == -2)
					// above all, put at the absolute top, skipping folders
					MoveLayerTo(_draggedLayer, 0, true);
				else if (hoveredLayer == -3)
					// below all, put at the absolute bottom, skipping folders
					MoveLayerTo(_draggedLayer, _layers.size(), true);
				else
					MoveLayerTo(_draggedLayer, hoveredLayer);
			}
			useInput = true;
		}
		_draggedLayer = -1;
		_dragActive = false;
	}

	// test if mouse is within the layers window
	if (mouseY > _maxCursorDragY)
		return false;

	// If a mouse is newly down on a layer, save which layer and start the clock
	if (mousePressed == true && hoveredLayer >= 0)
	{
		if (_lastDragMouseDown == false)
		{
			_layerDragTimer.restart();
			_draggedLayer = hoveredLayer;
		}
	}

	// if mouse is pressed and held for long enough, drag
	if (mousePressed == true && _draggedLayer != -1 && _layerDragTimer.getElapsedTime().asSeconds() > 0.2)
	{
		_dragActive = true;
		useInput = true;

		_layerDragPos = { mouseX, mouseY };
	}

	_lastDragMouseDown = mousePressed;

	return useInput;
}

int LayerManager::GetLayerUnderCursor(float mouseX, float mouseY)
{
	bool aboveAll = true;
	bool belowAll = true;
	for (int l = 0; l < _layers.size(); l++)
	{
		auto& layer = _layers[l];
		float minX = layer._lastHeaderScreenPos.x;
		float minY = layer._lastHeaderScreenPos.y;
		float maxX = minX + layer._lastHeaderSize.x;
		float maxY = minY + layer._lastHeaderSize.y;

		if (mouseY > minY && minY != -1)
			aboveAll = false;

		if (mouseY < maxY)
			belowAll = false;

		if (mouseX >= minX && mouseX <= maxX && mouseY >= minY && mouseY <= maxY)
		{
			return l;
		}
	}

	if (aboveAll)
		return -2;

	if (belowAll)
		return -3;

	return -1;
}

void LayerManager::MoveLayerUp(int moveUp)
{
	int position = moveUp - 1;

	if (position < 0)
		return;

	LayerInfo& origLayer = _layers[moveUp];
	LayerInfo* targetLayer = &_layers[position];

	while (targetLayer->_inFolder != origLayer._inFolder)
	{
		position--;
		if (position < 0)
			return;

		targetLayer = &_layers[position];
	}

	MoveLayerTo(moveUp, position, origLayer._inFolder == "");
}

void LayerManager::MoveLayerDown(int moveDown)
{
	int position = moveDown + 1;

	if (position >= _layers.size())
		return;

	LayerInfo& origLayer = _layers[moveDown];
	LayerInfo* targetLayer = &_layers[position];

	while (targetLayer->_inFolder != origLayer._inFolder)
	{
		position++;
		if (position >= _layers.size())
			return;

		targetLayer = &_layers[position];
	}

	MoveLayerTo(moveDown, position, origLayer._inFolder == "");
}

void LayerManager::RemoveLayer(LayerInfo* toRemove)
{
	for (int l = 0; l < _layers.size(); l++)
	{
		if (&_layers[l] == toRemove)
		{
			RemoveLayer(l);
			break;
		}
	}
}

void LayerManager::MoveLayerUp(LayerInfo* moveUp)
{
	for (int l = 0; l < _layers.size(); l++)
	{
		if (&_layers[l] == moveUp)
		{
			MoveLayerUp(l);
			break;
		}
	}
}

void LayerManager::MoveLayerDown(LayerInfo* moveDown)
{
	for (int l = 0; l < _layers.size(); l++)
	{
		if (&_layers[l] == moveDown)
		{
			MoveLayerDown(l);
			break;
		}
	}
}

void LayerManager::MakePortablePath(std::string& path, bool xmlRelative, fs::path xmlPath)
{
	if(!xmlRelative)
		path = fs::proximate(path, _appConfig->_appLocation).string();
	else
		path = fs::proximate(path, xmlPath).string();
	std::replace(path.begin(), path.end(), '\\', '/');
}

bool LayerManager::SaveLayers(const std::string& settingsFileName, bool makePortable, bool copyImages, bool optimise)
{
	if (_loadingFinished == false)
	{
		return false;
	}
	else if (_loadingThread != nullptr)
	{
		if (_loadingThread->joinable())
			_loadingThread->join();

		delete _loadingThread;
		_loadingThread = nullptr;
	}

	_errorMessage = "";

	tinyxml2::XMLDocument doc;

	bool xmlRelative = _appConfig->_savePortableRelativeToXML || _isPortableRelativeToXML;

	doc.LoadFile(settingsFileName.c_str());

	logToFile(_appConfig, "Saving " + settingsFileName);

	if (doc.Error())
	{
		doc.LoadFile((_appConfig->_appLocation + settingsFileName).c_str());
	}

	auto root = doc.FirstChildElement("Config");
	if (!root)
		root = doc.InsertFirstChild(doc.NewElement("Config"))->ToElement();

	if (!root)
	{
		_errorMessage = LangStr("lm.ConfigSaveError") + settingsFileName;
		logToFile(_appConfig, "Save Failed: " + _errorMessage);
		return false;
	}

	root->SetAttribute("XMLRelative", xmlRelative);

	auto layers = root->FirstChildElement("layers");
	if (!layers)
		layers = root->InsertFirstChild(doc.NewElement("layers"))->ToElement();

	if (!layers)
	{
		_errorMessage = LangStr("lm.LayerSaveError") + settingsFileName;
		logToFile(_appConfig, "Save Failed: " + _errorMessage);
		return false;
	}

	fs::path settingsFileDir = fs::path(settingsFileName).remove_filename();

	if (makePortable && copyImages)
	{
		fs::path targetFolder(_appConfig->_appLocation);

		if (xmlRelative)
			targetFolder = settingsFileDir;

		targetFolder.append(_layerSetName);
		std::error_code cec;
		fs::create_directory(targetFolder, cec);

		fs::copy_options copyOpts = fs::copy_options::overwrite_existing;
		for (auto& layer : _layers)
		{
			for (auto& sp : layer._sprites)
			{
				CopyFileAndUpdatePath(sp.second.path, targetFolder, copyOpts);
			}
		}

		if (optimise)
		{
			bool skipOptimised = true;

			sf::Clock updateTimer; 
			sf::RenderWindow progress;
			float progSizeY = 120;
			progress.create(sf::VideoMode(300, progSizeY), LangCStr("lm.OptimiseWindowTitle"), sf::Style::Titlebar);
			ImGui::SFML::Init(progress);
			ImGui::SFML::SetCurrentWindow(progress);

			bool checkReOptimise = false;
			for (auto& layer : _layers)
			{
				if (layer._preCropPivot.x != -99999)
				{
					checkReOptimise = true;
					continue;
				}

				for(auto& sp : layer._sprites)
					if (sp.second->_optimised || sp.second->_preCropSize != sf::Vector2f(0.f, 0.f))
					{
						checkReOptimise = true;
						continue;
					}
			}

			while (checkReOptimise)
			{
				ImGui::SFML::Update(progress, updateTimer.restart());

				sf::Event evt;
				while(progress.pollEvent(evt))
					ImGui::SFML::ProcessEvent(progress, evt);

				ImGui::SetNextWindowSizeConstraints({ 300, progSizeY }, { 300, progSizeY });
				ImGui::SetNextWindowPos({ 0, 0 }, 0, { 0, 0 });
				ImGui::Begin(LangCStr("lm.OptimiseConfirmTitle"), 0, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);

				ImGui::TextWrapped(LangCStr("lm.OptimiseConfirmMsg"));

				if (LesserButton(LangCStr("lm.OptimiseConfirmYes")))
				{
					skipOptimised = false;
					checkReOptimise = false;
				}

				if (ImGui::Button(LangCStr("lm.OptimiseConfirmNo")))
				{
					skipOptimised = true;
					checkReOptimise = false;
				}

				ImGui::End();
				ImGui::EndFrame();
				ImGui::SFML::Render(progress);
				progress.display();

				std::this_thread::sleep_for(std::chrono::milliseconds(16));
			}

			int layerNum = 0;
			for (auto& layer : _layers)
			{
				logToFile(_appConfig, LangCStr("lm.Optimising") + layer._name + "...");
				layer.OptimiseSprites(skipOptimised);
			
				ImGui::SFML::Update(progress, updateTimer.restart());

				ImGui::SetNextWindowSizeConstraints({ 300, progSizeY }, { 300, progSizeY });
				ImGui::SetNextWindowPos({ 0, 0 }, 0, { 0, 0 });
				ImGui::Begin(LangCStr("lm.PleaseWait"), 0, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);

				ImGui::AlignTextToFramePadding();
				std::string txt = LangCStr("lm.Optimising") + layer._name + "...";
				TextCentered(ANSIToUTF8(txt).c_str());

				ImGui::ProgressBar((float)layerNum / _layers.size());
				layerNum++;

				ImGui::End();
				ImGui::EndFrame();
				ImGui::SFML::Render(progress);
				progress.display();
			}
			ImGui::SFML::Shutdown(progress);
			progress.close();
		}
	}

	layers->DeleteChildren();

	ResetStates();

	for (int l = 0; l < _layers.size(); l++)
	{
		auto thisLayer = layers->InsertEndChild(doc.NewElement("layer"))->ToElement();

		auto& layer = _layers[l];

		thisLayer->SetAttribute("id", layer._id.c_str());

		thisLayer->SetAttribute("name", layer._name.c_str());
		thisLayer->SetAttribute("visible", layer._visible);

		SaveColor(thisLayer, &doc, "layerColor", layer._layerColor);

		auto tagsElement = thisLayer->InsertNewChildElement("TagList");
		for (auto& t : layer._tags)
		{
			auto tagElement = tagsElement->InsertNewChildElement("Tag");
			tagElement->SetText(t.c_str());
			tagElement->SetAttribute("visible", _tagDefaults[t]);
		}

		thisLayer->SetAttribute("scaleX", layer._scale.x);
		thisLayer->SetAttribute("scaleY", layer._scale.y);
		thisLayer->SetAttribute("posX", layer._pos.x);
		thisLayer->SetAttribute("posY", layer._pos.y);
		thisLayer->SetAttribute("rot", layer._rot);

		if (layer._isFolder == false)
		{
			thisLayer->SetAttribute("talking", layer._swapWhenTalking);
			thisLayer->SetAttribute("talkThreshold", layer._talkThreshold);
			thisLayer->SetAttribute("smoothInput", layer._smoothTalkFactor);
			thisLayer->SetAttribute("smoothAmount", layer._smoothTalkFactorSize);
			thisLayer->SetAttribute("restartOnSwap", layer._restartTalkAnim);
			thisLayer->SetAttribute("usePhonemes", layer._usePhonemes);
			thisLayer->SetAttribute("separatePhonemeTints", layer._separatePhonemeTints);

			thisLayer->SetAttribute("useBlink", layer._useBlinkFrame);
			thisLayer->SetAttribute("talkBlink", layer._blinkWhileTalking);
			thisLayer->SetAttribute("blinkTime", layer._blinkDelay);
			thisLayer->SetAttribute("blinkDur", layer._blinkDuration);
			thisLayer->SetAttribute("blinkVar", layer._blinkVariation);

			thisLayer->SetAttribute("bounceType", layer._bounceType);
			thisLayer->SetAttribute("bounceHeight", layer._bounceMove.y);
			thisLayer->SetAttribute("bounceMoveX", layer._bounceMove.x);
			thisLayer->SetAttribute("bounceRotation", layer._bounceRotation);
			thisLayer->SetAttribute("bounceScaleX", layer._bounceScale.x);
			thisLayer->SetAttribute("bounceScaleY", layer._bounceScale.y);

			thisLayer->SetAttribute("bounceTime", layer._bounceFrequency);

			thisLayer->SetAttribute("breathing", layer._idleMotionEnabled);
			thisLayer->SetAttribute("breathHeight", layer._breathMove.y);
			thisLayer->SetAttribute("breathTime", layer._breathFrequency);
			thisLayer->SetAttribute("breathMoveX", layer._breathMove.x);
			thisLayer->SetAttribute("breathScaleX", layer._breathScale.x);
			thisLayer->SetAttribute("breathScaleY", layer._breathScale.y);
			thisLayer->SetAttribute("breathCircular", layer._breathCircular);
			thisLayer->SetAttribute("breatheWhileTalking", layer._breatheWhileTalking);

			thisLayer->SetAttribute("breathRotation", layer._breathRotation);
			thisLayer->SetAttribute("doBreathTint", layer._doBreathTint);
			SaveColor(thisLayer, &doc, "breathTint", layer._breathTint);

			thisLayer->SetAttribute("screaming", layer._scream);
			thisLayer->SetAttribute("screamThreshold", layer._screamThreshold);
			thisLayer->SetAttribute("screamVibrate", layer._screamVibrate);
			thisLayer->SetAttribute("screamVibrateAmount", layer._screamVibrateAmount);
			thisLayer->SetAttribute("screamVibrateSpeed", layer._screamVibrateSpeed);
			thisLayer->SetAttribute("minScreamTime", layer._minScreamTime);

			thisLayer->SetAttribute("constantHeight", layer._constantPos.y);
			thisLayer->SetAttribute("constantMoveX", layer._constantPos.x);
			thisLayer->SetAttribute("constantRotation", layer._constantRot);
			thisLayer->SetAttribute("constantScaleX", layer._constantScale.x);
			thisLayer->SetAttribute("constantScaleY", layer._constantScale.y);

			thisLayer->SetAttribute("restartAnimsOnVisible", layer._restartAnimsOnVisible);

			if (makePortable)
			{
				for (auto& sp : layer._sprites)
				{
					MakePortablePath(sp.second.path, xmlRelative, settingsFileDir);
				}
			}

			for (int s = SP_IDLE; s < SP_END; s++)
			{
				auto& sp = layer._sprites[(SpriteType)s];

				if (!sp || sp.path == "")
					continue;

				auto sprElement = thisLayer->InsertNewChildElement((std::string(g_spriteElements[s]) + "Sprite").c_str());

				sprElement->SetAttribute("path", sp.path.c_str());
				SaveColor(sprElement, &doc, "tint", sp.tint);

				sprElement->SetAttribute("idleOffsetX", sp->_offsetFromIdle.x);
				sprElement->SetAttribute("idleOffsetY", sp->_offsetFromIdle.y);

				sprElement->SetAttribute("optimised", sp->_optimised);
				if (sp->_optimised)
				{
					sprElement->SetAttribute("origSizeX", sp->_preCropSize.x);
					sprElement->SetAttribute("origSizeY", sp->_preCropSize.y);
					sprElement->SetAttribute("cropOffsetX", sp->_cropOffset.x);
					sprElement->SetAttribute("cropOffsetY", sp->_cropOffset.y);
				}

				if (sp->FrameCount() > 1 || sp->GridSize() != sf::Vector2i(1, 1) || layer._animsSynced == true)
					SaveAnimInfo(sprElement, &doc, "anim", *sp.sprite, layer._animsSynced);

			}

			thisLayer->SetAttribute("syncAnims", layer._animsSynced);

			thisLayer->SetAttribute("smoothTalkTint", layer._smoothTalkTint);

			thisLayer->SetAttribute("pivotX", layer._pivot.x);
			thisLayer->SetAttribute("pivotY", layer._pivot.y);
			thisLayer->SetAttribute("preCropPivotX", layer._preCropPivot.x);
			thisLayer->SetAttribute("preCropPivotY", layer._preCropPivot.y);

			thisLayer->SetAttribute("rotateChildren", layer._passRotationToChildLayers);

			thisLayer->SetAttribute("motionParent", layer._motionParent.c_str());
			thisLayer->SetAttribute("motionDelayTime", layer._motionDelay);
			thisLayer->SetAttribute("hideWithParent", layer._hideWithParent);
			thisLayer->SetAttribute("motionDrag", layer._motionDrag);
			thisLayer->SetAttribute("motionSpring", layer._motionSpring);
			thisLayer->SetAttribute("distanceLimit", layer._distanceLimit);
			thisLayer->SetAttribute("rotationEffect", layer._rotationEffect);
			thisLayer->SetAttribute("inheritTint", layer._inheritTint);

			thisLayer->SetAttribute("allowIndividualMotion", layer._allowIndividualMotion);
			thisLayer->SetAttribute("rotationIgnorePivots", layer._physicsIgnorePivots);

			thisLayer->SetAttribute("motionStretch", (int)layer._motionStretch);
			thisLayer->SetAttribute("stretchStrengthX", layer._motionStretchStrength.x);
			thisLayer->SetAttribute("stretchStrengthY", layer._motionStretchStrength.y);
			thisLayer->SetAttribute("stretchMinX", layer._stretchScaleMin.x);
			thisLayer->SetAttribute("stretchMinY", layer._stretchScaleMin.y);
			thisLayer->SetAttribute("stretchMaxX", layer._stretchScaleMax.x);
			thisLayer->SetAttribute("stretchMaxY", layer._stretchScaleMax.y);

			thisLayer->SetAttribute("weightPosX", layer._weightDirection.x);
			thisLayer->SetAttribute("weightPosY", layer._weightDirection.y);

			thisLayer->SetAttribute("useGlobalTracking", layer._useGlobalTracking);

			thisLayer->SetAttribute("trackingEnabled", layer._trackingEnabled);
			thisLayer->SetAttribute("trackingType", layer._trackingType);
			thisLayer->SetAttribute("followElliptical", layer._uniqueTrackingMotion->_followElliptical);
			thisLayer->SetAttribute("mouseNeutralX", layer._uniqueTracking->_mouseNeutralPos.x);
			thisLayer->SetAttribute("mouseNeutralY", layer._uniqueTracking->_mouseNeutralPos.y);
			thisLayer->SetAttribute("mouseAreaX", layer._uniqueTracking->_mouseAreaSize.x);
			thisLayer->SetAttribute("mouseAreaY", layer._uniqueTracking->_mouseAreaSize.y);
			thisLayer->SetAttribute("neutralFollowsWindow", layer._uniqueTracking->_mouseNeutralFollowsWindow);

			thisLayer->SetAttribute("trackingAxis", layer._uniqueTracking->_trackingAxis);
			thisLayer->SetAttribute("trackingDeadzone", layer._uniqueTracking->_axisDeadzone);

			thisLayer->SetAttribute("trackingAxisRangeHX", layer._uniqueTracking->_axisRangeH.x);
			thisLayer->SetAttribute("trackingAxisRangeHY", layer._uniqueTracking->_axisRangeH.y);
			thisLayer->SetAttribute("trackingAxisRangeVX", layer._uniqueTracking->_axisRangeV.x);
			thisLayer->SetAttribute("trackingAxisRangeVY", layer._uniqueTracking->_axisRangeV.y);

			thisLayer->SetAttribute("trackingSmooth", layer._uniqueTrackingMotion->_trackingSmooth);
			thisLayer->SetAttribute("trackingLimitX", layer._uniqueTrackingMotion->_trackingMoveLimits.x);
			thisLayer->SetAttribute("trackingLimitY", layer._uniqueTrackingMotion->_trackingMoveLimits.y);
			thisLayer->SetAttribute("untrackedWhenHidden", layer._uniqueTrackingMotion->_trackingOffWhenHidden);
			thisLayer->SetAttribute("mouseEffect", layer._mouseEffect);
			thisLayer->SetAttribute("joypadEffect", layer._joypadEffect);
			thisLayer->SetAttribute("trackingRotLimitX", layer._uniqueTrackingMotion->_trackingRotation.x);
			thisLayer->SetAttribute("trackingRotLimitY", layer._uniqueTrackingMotion->_trackingRotation.y);

			thisLayer->SetAttribute("trackingSelect", layer._uniqueTracking->_trackingSelect);
			if (layer._uniqueTracking->_trackingSelect == LayerInfo::TRACKINGSELECT_SPECIFIC)
			{
				thisLayer->SetAttribute("trackingControllerName", layer._uniqueTracking->_trackingJoystick.second.name.c_str());
				thisLayer->SetAttribute("trackingControllerAlikeIdx", layer._uniqueTracking->_trackingJoystick.second.alikeIdx);
			}

			thisLayer->SetAttribute("trackingScaleMode", layer._uniqueTrackingMotion->_trackingScaleMode);
			thisLayer->SetAttribute("trackingScaleHorizontalX", layer._uniqueTrackingMotion->_trackingScaleHorizontal.x);
			thisLayer->SetAttribute("trackingScaleHorizontalY", layer._uniqueTrackingMotion->_trackingScaleHorizontal.y);
			thisLayer->SetAttribute("trackingScaleVerticalX", layer._uniqueTrackingMotion->_trackingScaleVertical.x);
			thisLayer->SetAttribute("trackingScaleVerticalY", layer._uniqueTrackingMotion->_trackingScaleVertical.y);
			thisLayer->SetAttribute("clampTrackingScale", layer._uniqueTrackingMotion->_clampTrackingScale);
			thisLayer->SetAttribute("trackingScaleClampX", layer._uniqueTrackingMotion->_trackingScaleClamp.x);
			thisLayer->SetAttribute("trackingScaleClampY", layer._uniqueTrackingMotion->_trackingScaleClamp.y);
			thisLayer->SetAttribute("trackingScaleAbsolute", layer._uniqueTrackingMotion->_trackingScaleAbsolute);

			thisLayer->SetAttribute("motionTimerID", layer.motionTimerID.c_str());
			thisLayer->SetAttribute("bounceTimerID", layer.bounceTimerID.c_str());
			thisLayer->SetAttribute("blinkSyncID", layer.blinkSyncID.c_str());

			thisLayer->SetAttribute("pinLoaded", layer._pinLoaded);

			std::string bmName = "bm.b00Normal";
			for (auto& bm : g_blendmodes)
				if (bm.second == layer._blendMode)
					bmName = bm.first;

			thisLayer->SetAttribute("blendMode", bmName.c_str());

			thisLayer->SetAttribute("scaleFilter", (bool)layer._scaleFiltering);
			thisLayer->SetAttribute("alphaCutoff", layer._alphaClip);

			thisLayer->SetAttribute("clipID", layer._clipID.c_str());
			thisLayer->SetAttribute("clipInvert", layer._isClipInverted);
			thisLayer->SetAttribute("clipToMultiple", layer._clipToMultiple);
			if (layer._clipToMultiple && layer._clipIDs.size() > 0)
			{
				auto clipIDElement = thisLayer->FirstChildElement("clipIDs");
				if (!clipIDElement)
					clipIDElement = thisLayer->InsertFirstChild(doc.NewElement("clipIDs"))->ToElement();
				clipIDElement->DeleteChildren();

				for (int cl = 0; cl < layer._clipIDs.size(); cl++)
				{
					auto thisID = clipIDElement->InsertEndChild(doc.NewElement("id"))->ToElement();
					thisID->SetText(layer._clipIDs[cl].c_str());
				}
			}
		}

		thisLayer->SetAttribute("isFolder", layer._isFolder);

		if (layer._isFolder == false)
		{
			thisLayer->SetAttribute("inFolder", layer._inFolder.c_str());
		}

		auto folderContent = thisLayer->FirstChildElement("folderContent");
		if (!folderContent)
			folderContent = thisLayer->InsertFirstChild(doc.NewElement("folderContent"))->ToElement();

		folderContent->DeleteChildren();

		for (int h = 0; h < layer._folderContents.size(); h++)
		{
			auto thisID = folderContent->InsertEndChild(doc.NewElement("id"))->ToElement();
			thisID->SetText(layer._folderContents[h].c_str());
		}
	}

	root->SetAttribute("globalScaleX", _globalScale.x);
	root->SetAttribute("globalScaleY", _globalScale.y);
	root->SetAttribute("globalPosX", _globalPos.x);
	root->SetAttribute("globalPosY", _globalPos.y);
	root->SetAttribute("globalRot", _globalRot);

	root->SetAttribute("statesPassThrough", _statesPassThrough);
	root->SetAttribute("statesHideUnaffected", _statesHideUnaffected);
	root->SetAttribute("statesIgnoreAxis", _statesIgnoreStick);

	root->SetAttribute("DisableRotationEffectFix", _appConfig->_undoRotationEffectFix);

	auto globalTracking = root->FirstChildElement("GlobalTracking");
	if (!globalTracking)
		globalTracking = root->InsertNewChildElement("GlobalTracking");
	
	globalTracking->SetAttribute("followElliptical", _globalTrackingMotion->_followElliptical);
	globalTracking->SetAttribute("mouseNeutralX", _globalTracking->_mouseNeutralPos.x);
	globalTracking->SetAttribute("mouseNeutralY", _globalTracking->_mouseNeutralPos.y);
	globalTracking->SetAttribute("mouseAreaX", _globalTracking->_mouseAreaSize.x);
	globalTracking->SetAttribute("mouseAreaY", _globalTracking->_mouseAreaSize.y);
	globalTracking->SetAttribute("neutralFollowsWindow", _globalTracking->_mouseNeutralFollowsWindow);

	globalTracking->SetAttribute("trackingAxis", _globalTracking->_trackingAxis);
	globalTracking->SetAttribute("trackingDeadzone", _globalTracking->_axisDeadzone);

	globalTracking->SetAttribute("trackingAxisRangeHX", _globalTracking->_axisRangeH.x);
	globalTracking->SetAttribute("trackingAxisRangeHY", _globalTracking->_axisRangeH.y);
	globalTracking->SetAttribute("trackingAxisRangeVX", _globalTracking->_axisRangeV.x);
	globalTracking->SetAttribute("trackingAxisRangeVY", _globalTracking->_axisRangeV.y);

	globalTracking->SetAttribute("trackingSmooth", _globalTrackingMotion->_trackingSmooth);
	globalTracking->SetAttribute("trackingLimitX", _globalTrackingMotion->_trackingMoveLimits.x);
	globalTracking->SetAttribute("trackingLimitY", _globalTrackingMotion->_trackingMoveLimits.y);
	globalTracking->SetAttribute("untrackedWhenHidden", _globalTrackingMotion->_trackingOffWhenHidden);
	globalTracking->SetAttribute("trackingRotLimitX", _globalTrackingMotion->_trackingRotation.x);
	globalTracking->SetAttribute("trackingRotLimitY", _globalTrackingMotion->_trackingRotation.y);

	globalTracking->SetAttribute("trackingSelect", _globalTracking->_trackingSelect);
	if (_globalTracking->_trackingSelect == LayerInfo::TRACKINGSELECT_SPECIFIC)
	{
		globalTracking->SetAttribute("trackingControllerName", _globalTracking->_trackingJoystick.second.name.c_str());
		globalTracking->SetAttribute("trackingControllerAlikeIdx", _globalTracking->_trackingJoystick.second.alikeIdx);
	}

	globalTracking->SetAttribute("trackingScaleMode", _globalTrackingMotion->_trackingScaleMode);
	globalTracking->SetAttribute("trackingScaleHorizontalX", _globalTrackingMotion->_trackingScaleHorizontal.x);
	globalTracking->SetAttribute("trackingScaleHorizontalY", _globalTrackingMotion->_trackingScaleHorizontal.y);
	globalTracking->SetAttribute("trackingScaleVerticalX", _globalTrackingMotion->_trackingScaleVertical.x);
	globalTracking->SetAttribute("trackingScaleVerticalY", _globalTrackingMotion->_trackingScaleVertical.y);
	globalTracking->SetAttribute("clampTrackingScale", _globalTrackingMotion->_clampTrackingScale);
	globalTracking->SetAttribute("trackingScaleClampX", _globalTrackingMotion->_trackingScaleClamp.x);
	globalTracking->SetAttribute("trackingScaleClampY", _globalTrackingMotion->_trackingScaleClamp.y);
	globalTracking->SetAttribute("trackingScaleAbsolute", _globalTrackingMotion->_trackingScaleAbsolute);


	auto canvasPresets = root->FirstChildElement("CanvasPresets");
	if (!canvasPresets)
		canvasPresets = root->InsertFirstChild(doc.NewElement("CanvasPresets"))->ToElement();

	if (!canvasPresets)
	{
		_errorMessage = LangStr("lm.CanvasSaveError") + settingsFileName;
		logToFile(_appConfig, "Save Failed: " + _errorMessage);
		return false;
	}

	canvasPresets->DeleteChildren();

	canvasPresets->SetAttribute("currentPreset", _currentGlobalPreset);

	for (int gp = 0; gp < _globalPresets.size(); gp++)
	{
		auto thisPresetElmt = canvasPresets->InsertEndChild(doc.NewElement("Preset"))->ToElement();
		const auto& thisPreset = _globalPresets[gp];

		thisPresetElmt->SetAttribute("name", thisPreset._name.c_str());
		thisPresetElmt->SetAttribute("scaleX", thisPreset._scale.x);
		thisPresetElmt->SetAttribute("scaleY", thisPreset._scale.y);
		thisPresetElmt->SetAttribute("posX", thisPreset._pos.x);
		thisPresetElmt->SetAttribute("posY", thisPreset._pos.y);
		thisPresetElmt->SetAttribute("rot", thisPreset._rot);
	}

	auto hotkeys = root->FirstChildElement("hotkeys");
	if (!hotkeys)
		hotkeys = root->InsertFirstChild(doc.NewElement("hotkeys"))->ToElement();

	if (!hotkeys)
	{
		_errorMessage = LangStr("lm.HotkeysSaveError") + settingsFileName;
		logToFile(_appConfig, "Save Failed: " + _errorMessage);
		return false;
	}

	hotkeys->DeleteChildren();

	for (int h = 0; h < _states.size(); h++)
	{
		auto thisHotkey = hotkeys->InsertEndChild(doc.NewElement("hotkey"))->ToElement();
		const auto& stateInfo = _states[h];

		thisHotkey->SetAttribute("enabled", stateInfo._enabled);

		thisHotkey->SetAttribute("name", stateInfo._name.c_str());

		if (stateInfo._key != sf::Keyboard::Unknown)
			thisHotkey->SetAttribute("key", (int)stateInfo._key);
		if (stateInfo._scancode != sf::Keyboard::Scan::Unknown)
			thisHotkey->SetAttribute("scancode", (int)stateInfo._scancode);

		thisHotkey->SetAttribute("ctrl", stateInfo._ctrl);
		thisHotkey->SetAttribute("shift", stateInfo._shift);
		thisHotkey->SetAttribute("alt", stateInfo._alt);

		thisHotkey->SetAttribute("axis", (int)stateInfo._jAxis);
		thisHotkey->SetAttribute("btn", stateInfo._jButton);
		thisHotkey->SetAttribute("jpadID", stateInfo._jPadID);
		thisHotkey->SetAttribute("axisDir", stateInfo._jDir);

		thisHotkey->SetAttribute("mouseButton", stateInfo._mouseButton);

		thisHotkey->SetAttribute("timeout", stateInfo._timeout);
		thisHotkey->SetAttribute("useTimeout", stateInfo._useTimeout);
		thisHotkey->SetAttribute("activeType", stateInfo._activeType);
		thisHotkey->SetAttribute("canTrigger", stateInfo._canTrigger);
		thisHotkey->SetAttribute("threshold", stateInfo._threshold);

		thisHotkey->DeleteAttribute("toggle");

		thisHotkey->SetAttribute("schedule", stateInfo._schedule);
		thisHotkey->SetAttribute("interval", stateInfo._intervalTime);
		thisHotkey->SetAttribute("variation", stateInfo._intervalVariation);

		{
			std::scoped_lock lockState(_stateLocks[h]);
			for (auto& state : stateInfo._layerStates)
			{
				if (state.second != StatesInfo::State::NoChange)
				{
					auto thisState = thisHotkey->InsertEndChild(doc.NewElement("state"))->ToElement();
					thisState->SetAttribute("id", state.first.c_str());
					thisState->SetAttribute("state", state.second);

				}
			}
			for (auto& tagState : stateInfo._tagStates)
			{
				if (tagState.second != StatesInfo::State::NoChange)
				{
					auto thisState = thisHotkey->InsertEndChild(doc.NewElement("tagState"))->ToElement();
					thisState->SetAttribute("tagId", tagState.first.c_str());
					thisState->SetAttribute("state", tagState.second);
				}
			}
		}
	}

	std::string outFile = settingsFileName;
	if (outFile.find("/") == std::string::npos && outFile.find("\\") == std::string::npos)
	{
		outFile = fs::path(_appConfig->_appLocation).append(outFile).string();
	}

	doc.SaveFile(outFile.c_str());

	if (doc.Error())
	{
		_errorMessage = LangStr("lm.DocSaveError") + outFile;
		logToFile(_appConfig, "Save Failed: " + _errorMessage);
		return false;
	}

	logToFile(_appConfig, "Saved Layer Set " + outFile);

	_lastSavedLocation = outFile;

	return true;
}

bool LayerManager::LoadLayers(const std::string& settingsFileName)
{
	if (!_loadingFinished)
		return false;

	_loadingFinished = false;

	_errorMessage = "";
	_loadingProgress = "";

	_loadingPath = fs::path(settingsFileName).replace_extension(".xml").string();

	if (_loadingThread != nullptr)
	{
		if (_loadingThread->joinable())
			_loadingThread->join();

		delete _loadingThread;
		_loadingThread = nullptr;
	}

	GamePad::enumerateGamePads();

	logToFile(_appConfig, "Loading " + settingsFileName);

	_loadingThread = new std::thread([&]
		{
			tinyxml2::XMLDocument doc;
			doc.LoadFile(_loadingPath.c_str());

			if (doc.Error())
			{
				logToFile(_appConfig, doc.ErrorStr());

				_loadingPath = _appConfig->_appLocation + _loadingPath;
				doc.LoadFile((_loadingPath).c_str());

				if (doc.Error())
				{
					if (fs::path(_loadingPath).filename() != "lastLayers.xml")
						_errorMessage = LangStr("lm.DocError") + _loadingPath;

					_loadingPath = "";
					_loadingFinished = true;
					_uiConfig->_menuShowing = true;
					logToFile(_appConfig, doc.ErrorStr());
					logToFile(_appConfig, "Load Failed: " + _errorMessage);
					return;
				}
			}

			auto root = doc.FirstChildElement("Config");
			if (!root)
			{
				_errorMessage = LangStr("lm.ConfigError") + _loadingPath;
				_loadingPath = "";
				_loadingFinished = true;
				_uiConfig->_menuShowing = true;
				logToFile(_appConfig, "Load Failed: " + _errorMessage);
				return;
			}

			bool xmlRelative = false;
			root->QueryAttribute("XMLRelative", &xmlRelative);
			_isPortableRelativeToXML = xmlRelative;
			std::error_code ec;
			fs::path settingsFileDir = fs::absolute(fs::path(_loadingPath), ec).remove_filename();

			auto layers = root->FirstChildElement("layers");
			if (!layers)
			{
				_errorMessage = LangStr("lm.LayerError") + _loadingPath;
				_loadingPath = "";
				_loadingFinished = true;
				_uiConfig->_menuShowing = true;
				logToFile(_appConfig, "Load Failed: " + _errorMessage);
				return;
			}

			_loadingFinished = false;

			if (!_mergingLayerSet)
			{
				_statesOrder.clear();
				_layers.clear();
				_textureMan->Reset();
				_croppedImages.clear();
				_lastSavedLocation = _loadingPath;
				_tagList.clear();
			}

			auto thisLayer = layers->FirstChildElement("layer");
			int layerCount = 0;
			while (thisLayer)
			{
				const char* c_guid = thisLayer->Attribute("id");
				if (!c_guid)
					break;

				std::string guid = c_guid;

				const char* name = thisLayer->Attribute("name");
				if (!name)
					break;

				if (_mergingLayerSet)
				{
					if (GetLayer(guid) != nullptr)
					{
						if (_mergeAcceptDuplicates)
						{
							GenerateGuid(guid);
						}
						else
						{
							thisLayer = thisLayer->NextSiblingElement("layer");
							continue;
						}
					}
				}

				LayerInfo* pLayer = nullptr;

				if (_mergingLayerSet)
				{
					_layers.insert(_layers.begin() + layerCount, LayerInfo());
					pLayer = &_layers[layerCount];
				}
				else
				{
					_layers.emplace_back(LayerInfo());
					pLayer = &_layers.back();
				}

				layerCount++;

				LayerInfo& layer = *pLayer;
				layer._pLayerMan = this;

				layer._id = guid;
				layer._name = name;
				thisLayer->QueryAttribute("visible", &layer._visible);

				layer._uniqueTracking = std::make_shared<LayerInfo::TrackingSettings>();
				layer._uniqueTrackingMotion = std::make_shared<LayerInfo::TrackingMotion>();

				layer._trackingSettings = layer._uniqueTracking.get();
				layer._trackingMotion = layer._uniqueTrackingMotion.get();

				_loadingProgress = name;

				auto tagsElement = thisLayer->FirstChildElement("TagList");
				if (tagsElement)
				{
					auto tagElement = tagsElement->FirstChildElement("Tag");
					while (tagElement)
					{
						auto tag = tagElement->GetText();
						layer._tags.insert(tag);
						_tagList[tag] = true;
						_tagFilters[tag] = false;
						tagElement->QueryAttribute("visible", &_tagDefaults[tag]);

						tagElement = tagElement->NextSiblingElement("Tag");
					}
				}


				thisLayer->QueryAttribute("talking", &layer._swapWhenTalking);
				thisLayer->QueryAttribute("talkThreshold", &layer._talkThreshold);
				thisLayer->QueryAttribute("smoothInput", &layer._smoothTalkFactor);
				thisLayer->QueryAttribute("smoothAmount", &layer._smoothTalkFactorSize);
				thisLayer->QueryAttribute("restartOnSwap", &layer._restartTalkAnim);
				thisLayer->QueryAttribute("usePhonemes", &layer._usePhonemes);
				thisLayer->QueryAttribute("separatePhonemeTints", &layer._separatePhonemeTints);

				thisLayer->QueryAttribute("useBlink", &layer._useBlinkFrame);
				thisLayer->QueryAttribute("talkBlink", &layer._blinkWhileTalking);
				thisLayer->QueryAttribute("blinkTime", &layer._blinkDelay);
				thisLayer->QueryAttribute("blinkDur", &layer._blinkDuration);
				thisLayer->QueryAttribute("blinkVar", &layer._blinkVariation);

				int bobtype = 0;
				thisLayer->QueryIntAttribute("bounceType", &bobtype);
				layer._bounceType = (LayerInfo::BounceType)bobtype;
				thisLayer->QueryAttribute("bounceHeight", &layer._bounceMove.y);
				thisLayer->QueryAttribute("bounceMoveX", &layer._bounceMove.x);
				thisLayer->QueryAttribute("bounceRotation", &layer._bounceRotation);
				thisLayer->QueryAttribute("bounceScaleX", &layer._bounceScale.x);
				thisLayer->QueryAttribute("bounceScaleY", &layer._bounceScale.y);
				if (layer._bounceScale.x != layer._bounceScale.y)
					layer._bounceScaleConstrain = false;

				thisLayer->QueryAttribute("bounceTime", &layer._bounceFrequency);

				thisLayer->QueryAttribute("breathing", &layer._idleMotionEnabled);
				thisLayer->QueryAttribute("breathHeight", &layer._breathMove.y);
				thisLayer->QueryAttribute("breathTime", &layer._breathFrequency);
				thisLayer->QueryAttribute("breathMoveX", &layer._breathMove.x);
				thisLayer->QueryAttribute("breathScaleX", &layer._breathScale.x);
				thisLayer->QueryAttribute("breathScaleY", &layer._breathScale.y);
				if (layer._breathScale.x != layer._breathScale.y)
					layer._breathScaleConstrain = false;

				thisLayer->QueryAttribute("breathCircular", &layer._breathCircular);
				thisLayer->QueryAttribute("breatheWhileTalking", &layer._breatheWhileTalking);

				thisLayer->QueryAttribute("breathRotation", &layer._breathRotation);
				thisLayer->QueryAttribute("doBreathTint", &layer._doBreathTint);
				LoadColor(thisLayer, &doc, "breathTint", layer._breathTint);

				thisLayer->QueryAttribute("screaming", &layer._scream);
				thisLayer->QueryAttribute("screamThreshold", &layer._screamThreshold);
				thisLayer->QueryAttribute("screamVibrate", &layer._screamVibrate);
				thisLayer->QueryAttribute("screamVibrateAmount", &layer._screamVibrateAmount);
				thisLayer->QueryAttribute("screamVibrateSpeed", &layer._screamVibrateSpeed);
				thisLayer->QueryAttribute("minScreamTime", &layer._minScreamTime);

				thisLayer->QueryAttribute("constantHeight", &layer._constantPos.y);
				thisLayer->QueryAttribute("constantMoveX", &layer._constantPos.x);
				thisLayer->QueryAttribute("constantRotation", &layer._constantRot);
				thisLayer->QueryAttribute("constantScaleX", &layer._constantScale.x);
				thisLayer->QueryAttribute("constantScaleY", &layer._constantScale.y);

				thisLayer->QueryAttribute("restartAnimsOnVisible", &layer._restartAnimsOnVisible);

				fs::path oldCurrentPath = fs::current_path();
				fs::current_path(_appConfig->_appLocation);
				if (xmlRelative)
					fs::current_path(settingsFileDir);

#pragma region < V13.972 compatibility
				if (const char* idlePth = thisLayer->Attribute("idlePath"))
					layer._sprites[SP_IDLE].path = idlePth;
				if (const char* talkPth = thisLayer->Attribute("talkPath"))
					layer._sprites[SP_TALK].path = talkPth;
				if (const char* blkPth = thisLayer->Attribute("blinkPath"))
					layer._sprites[SP_BLINK].path = blkPth;
				if (const char* talkBlkPth = thisLayer->Attribute("talkBlinkPath"))
					layer._sprites[SP_TALKBLINK].path = talkBlkPth;
				if (const char* screamPth = thisLayer->Attribute("screamPath"))
					layer._sprites[SP_SCREAM].path = screamPth;

				if (layer._sprites[SP_IDLE].path != "")
					layer._sprites[SP_IDLE]->LoadFromTexture(_textureMan, TryAbsolutePath(layer._sprites[SP_IDLE].path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);
				if (layer._sprites[SP_TALK].path != "")
					layer._sprites[SP_TALK]->LoadFromTexture(_textureMan, TryAbsolutePath(layer._sprites[SP_TALK].path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);
				if (layer._sprites[SP_BLINK].path != "")
					layer._sprites[SP_BLINK]->LoadFromTexture(_textureMan, TryAbsolutePath(layer._sprites[SP_BLINK].path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);
				if (layer._sprites[SP_TALKBLINK].path != "")
					layer._sprites[SP_TALKBLINK]->LoadFromTexture(_textureMan, TryAbsolutePath(layer._sprites[SP_TALKBLINK].path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);
				if (layer._sprites[SP_SCREAM].path != "")
					layer._sprites[SP_SCREAM]->LoadFromTexture(_textureMan, TryAbsolutePath(layer._sprites[SP_SCREAM].path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);

				LoadAnimInfo(thisLayer, &doc, "idleAnim", *layer._sprites[SP_IDLE].sprite);
				LoadAnimInfo(thisLayer, &doc, "talkAnim", *layer._sprites[SP_TALK].sprite);
				LoadAnimInfo(thisLayer, &doc, "blinkAnim", *layer._sprites[SP_BLINK].sprite);
				LoadAnimInfo(thisLayer, &doc, "talkBlinkAnim", *layer._sprites[SP_TALKBLINK].sprite);
				LoadAnimInfo(thisLayer, &doc, "screamAnim", *layer._sprites[SP_SCREAM].sprite);

				LoadColor(thisLayer, &doc, "idleTint", layer._sprites[SP_IDLE].tint);
				LoadColor(thisLayer, &doc, "talkTint", layer._sprites[SP_TALK].tint);
				LoadColor(thisLayer, &doc, "blinkTint", layer._sprites[SP_BLINK].tint);
				LoadColor(thisLayer, &doc, "talkBlinkTint", layer._sprites[SP_TALKBLINK].tint);
				LoadColor(thisLayer, &doc, "screamTint", layer._sprites[SP_SCREAM].tint);
#pragma endregion

				for (int s = SP_IDLE; s < SP_END; s++)
				{
					auto& sp = layer._sprites[(SpriteType)s];
					auto sprElement = thisLayer->FirstChildElement((std::string(g_spriteElements[s]) + "Sprite").c_str());
					if (!sprElement)
						continue;

					if (const char* spritepath = sprElement->Attribute("path"))
						sp.path = spritepath;

					if (sp.path != "")
						sp->LoadFromTexture(_textureMan, TryAbsolutePath(sp.path).string(), 1, 1, 1, 1, { -1, -1 }, &_errorMessage);

					LoadColor(sprElement, &doc, "tint", sp.tint);

					sprElement->QueryAttribute("idleOffsetX", &sp->_offsetFromIdle.x);
					sprElement->QueryAttribute("idleOffsetY", &sp->_offsetFromIdle.y);

					sprElement->QueryAttribute("optimised", &sp->_optimised);
					if (sp->_optimised)
					{
						sprElement->QueryAttribute("origSizeX", &sp->_preCropSize.x);
						sprElement->QueryAttribute("origSizeY", &sp->_preCropSize.y);
						sprElement->QueryAttribute("cropOffsetX", &sp->_cropOffset.x);
						sprElement->QueryAttribute("cropOffsetY", &sp->_cropOffset.y);
					}

					LoadAnimInfo(sprElement, &doc, "anim", *sp.sprite);

				}

				fs::current_path(oldCurrentPath);

				thisLayer->QueryAttribute("syncAnims", &layer._animsSynced);

				if (layer._animsSynced)
					layer.SyncAnims(layer._animsSynced);

				LoadColor(thisLayer, &doc, "layerColor", layer._layerColor);

				thisLayer->QueryAttribute("smoothTalkTint", &layer._smoothTalkTint);

				layer._blinkTimer.restart();
				layer._isBlinking = false;
				layer._blinkVarDelay = GetRandom11() * layer._blinkVariation;

				thisLayer->QueryAttribute("scaleX", &layer._scale.x);
				thisLayer->QueryAttribute("scaleY", &layer._scale.y);
				thisLayer->QueryAttribute("posX", &layer._pos.x);
				thisLayer->QueryAttribute("posY", &layer._pos.y);
				thisLayer->QueryAttribute("rot", &layer._rot);

				thisLayer->QueryAttribute("pivotX", &layer._pivot.x);
				thisLayer->QueryAttribute("pivotY", &layer._pivot.y);
				thisLayer->QueryAttribute("preCropPivotX", &layer._preCropPivot.x);
				thisLayer->QueryAttribute("preCropPivotY", &layer._preCropPivot.y);

				///////////////////////////////////// TRACKING ////////////////////////////////////

				bool oldMouseTrack = false;
				thisLayer->QueryBoolAttribute("followMouse", &oldMouseTrack);
				if (oldMouseTrack)
				{
					layer._trackingType = LayerInfo::TRACKING_MOUSE;
					layer._trackingEnabled = true;
				}

				bool foundGlobalPreference = thisLayer->FindAttribute("useGlobalTracking");
				bool foundGlobalMotionPreference = thisLayer->FindAttribute("useGlobalMotion");


				thisLayer->QueryBoolAttribute("trackingEnabled", &layer._trackingEnabled);

				thisLayer->QueryIntAttribute("trackingType", (int*)&layer._trackingType);

				if (!foundGlobalPreference)
					layer._useGlobalTracking = !layer._trackingEnabled;
				else
					thisLayer->QueryBoolAttribute("useGlobalTracking", &layer._useGlobalTracking);

				if (!foundGlobalMotionPreference)
					layer._useGlobalTrackingMotion = !layer._trackingEnabled;
				else
					thisLayer->QueryBoolAttribute("useGlobalMotion", &layer._useGlobalTrackingMotion);

				thisLayer->QueryBoolAttribute("followElliptical", &layer._uniqueTrackingMotion->_followElliptical);
				thisLayer->QueryAttribute("mouseNeutralX", &layer._uniqueTracking->_mouseNeutralPos.x);
				thisLayer->QueryAttribute("mouseNeutralY", &layer._uniqueTracking->_mouseNeutralPos.y);
				thisLayer->QueryAttribute("mouseAreaX", &layer._uniqueTracking->_mouseAreaSize.x);
				thisLayer->QueryAttribute("mouseAreaY", &layer._uniqueTracking->_mouseAreaSize.y);
				thisLayer->QueryAttribute("neutralFollowsWindow", &layer._uniqueTracking->_mouseNeutralFollowsWindow);

				//kept for compatibility
				thisLayer->QueryAttribute("mouseLimitX", &layer._uniqueTrackingMotion->_trackingMoveLimits.x);
				thisLayer->QueryAttribute("mouseLimitY", &layer._uniqueTrackingMotion->_trackingMoveLimits.y);

				thisLayer->QueryAttribute("trackingAxis", (int*)&layer._uniqueTracking->_trackingAxis);
				thisLayer->QueryAttribute("trackingDeadzone", &layer._uniqueTracking->_axisDeadzone);

				thisLayer->QueryAttribute("trackingAxisRangeHX", &layer._uniqueTracking->_axisRangeH.x);
				thisLayer->QueryAttribute("trackingAxisRangeHY", &layer._uniqueTracking->_axisRangeH.y);
				thisLayer->QueryAttribute("trackingAxisRangeVX", &layer._uniqueTracking->_axisRangeV.x);
				thisLayer->QueryAttribute("trackingAxisRangeVY", &layer._uniqueTracking->_axisRangeV.y);

				thisLayer->QueryAttribute("trackingSmooth", &layer._uniqueTrackingMotion->_trackingSmooth);
				thisLayer->QueryAttribute("trackingLimitX", &layer._uniqueTrackingMotion->_trackingMoveLimits.x);
				thisLayer->QueryAttribute("trackingLimitY", &layer._uniqueTrackingMotion->_trackingMoveLimits.y);
				thisLayer->QueryBoolAttribute("untrackedWhenHidden", &layer._uniqueTrackingMotion->_trackingOffWhenHidden);
				thisLayer->QueryAttribute("mouseEffect", &layer._mouseEffect);
				thisLayer->QueryAttribute("joypadEffect", &layer._joypadEffect);
				thisLayer->QueryAttribute("trackingRotLimitX", &layer._uniqueTrackingMotion->_trackingRotation.x);
				thisLayer->QueryAttribute("trackingRotLimitY", &layer._uniqueTrackingMotion->_trackingRotation.y);

				thisLayer->QueryAttribute("trackingSelect", (int*)&layer._uniqueTracking->_trackingSelect);
				if (layer._uniqueTracking->_trackingSelect == LayerInfo::TRACKINGSELECT_SPECIFIC)
				{
					if (const char* ctrlrName = thisLayer->Attribute("trackingControllerName"))
					{
						//if a controller name exists, use that and let the index be set later
						layer._uniqueTracking->_trackingJoystick.first = -1;
						layer._uniqueTracking->_trackingJoystick.second.name = ctrlrName;
						thisLayer->QueryAttribute("trackingControllerAlikeIdx", &layer._uniqueTracking->_trackingJoystick.second.alikeIdx);

					}
					else
					{
						//(old method) take the controller index and hope it's right
						thisLayer->QueryAttribute("trackingControllerID", &layer._uniqueTracking->_trackingJoystick.first);
					}
				}
				else
					layer._uniqueTracking->_trackingJoystick = { -1, GamePadID() };

				thisLayer->QueryAttribute("trackingScaleMode", (int*)&layer._uniqueTrackingMotion->_trackingScaleMode);
				thisLayer->QueryAttribute("trackingScaleHorizontalX", &layer._uniqueTrackingMotion->_trackingScaleHorizontal.x);
				thisLayer->QueryAttribute("trackingScaleHorizontalY", &layer._uniqueTrackingMotion->_trackingScaleHorizontal.y);
				thisLayer->QueryAttribute("trackingScaleVerticalX", &layer._uniqueTrackingMotion->_trackingScaleVertical.x);
				thisLayer->QueryAttribute("trackingScaleVerticalY", &layer._uniqueTrackingMotion->_trackingScaleVertical.y);
				thisLayer->QueryBoolAttribute("clampTrackingScale", &layer._uniqueTrackingMotion->_clampTrackingScale);
				thisLayer->QueryAttribute("trackingScaleClampX", &layer._uniqueTrackingMotion->_trackingScaleClamp.x);
				thisLayer->QueryAttribute("trackingScaleClampY", &layer._uniqueTrackingMotion->_trackingScaleClamp.y);
				thisLayer->QueryAttribute("trackingScaleAbsolute", &layer._uniqueTrackingMotion->_trackingScaleAbsolute);

				if (layer._useGlobalTracking)
					layer._trackingSettings = _globalTracking.get();

				if (layer._useGlobalTrackingMotion)
					layer._trackingMotion = _globalTrackingMotion.get();

				//////////////////////////// MOTION INHERIT ///////////////////////////////////////////////////
				const char* mpguid = thisLayer->Attribute("motionParent");
				if (mpguid)
					layer._motionParent = mpguid;

				float motionDelayFrames = 0;
				if (thisLayer->QueryAttribute("motionDelay", &motionDelayFrames) == tinyxml2::XML_SUCCESS)
				{
					layer._motionDelay = motionDelayFrames * (1.0 / 60.0);
				}

				thisLayer->QueryAttribute("motionDelayTime", &layer._motionDelay);
				thisLayer->QueryAttribute("hideWithParent", &layer._hideWithParent);
				thisLayer->QueryAttribute("motionDrag", &layer._motionDrag);
				thisLayer->QueryAttribute("motionSpring", &layer._motionSpring);
				thisLayer->QueryAttribute("distanceLimit", &layer._distanceLimit);
				thisLayer->QueryAttribute("rotationEffect", &layer._rotationEffect);
				thisLayer->QueryAttribute("inheritTint", &layer._inheritTint);
				thisLayer->QueryAttribute("allowIndividualMotion", &layer._allowIndividualMotion);
				thisLayer->QueryAttribute("rotationIgnorePivots", &layer._physicsIgnorePivots);

				thisLayer->QueryAttribute("motionStretch", (int*)&layer._motionStretch);
				thisLayer->QueryAttribute("stretchStrengthX", &layer._motionStretchStrength.x);
				thisLayer->QueryAttribute("stretchStrengthY", &layer._motionStretchStrength.y);
				thisLayer->QueryAttribute("stretchMinX", &layer._stretchScaleMin.x);
				thisLayer->QueryAttribute("stretchMinY", &layer._stretchScaleMin.y);
				thisLayer->QueryAttribute("stretchMaxX", &layer._stretchScaleMax.x);
				thisLayer->QueryAttribute("stretchMaxY", &layer._stretchScaleMax.y);

				thisLayer->QueryAttribute("weightPosX", &layer._weightDirection.x);
				thisLayer->QueryAttribute("weightPosY", &layer._weightDirection.y);

				// default to true if it has no parents (v12.0 compatibility)
				if (layer._motionParent == "")
					layer._passRotationToChildLayers = true;

				thisLayer->QueryAttribute("rotateChildren", &layer._passRotationToChildLayers);

				const char* motionTimerID = thisLayer->Attribute("motionTimerID");
				if (motionTimerID)
					layer.motionTimerID = motionTimerID;
				const char* bounceTimerID = thisLayer->Attribute("bounceTimerID");
				if (bounceTimerID)
					layer.bounceTimerID = bounceTimerID;
				const char* blinkSyncID = thisLayer->Attribute("blinkSyncID");
				if (blinkSyncID)
					layer.blinkSyncID = blinkSyncID;


				thisLayer->QueryBoolAttribute("pinLoaded", &layer._pinLoaded);

				layer._blendMode = g_blendmodes.at("bm.b00Normal");
				if (const char* blend = thisLayer->Attribute("blendMode"))
				{
					std::string blendStr = blend;
					bool missingPrefix = false;
					if (blendStr.substr(0, 3) != "bm.")
						missingPrefix = true;

					for (auto bm : g_blendmodes)
					{
						if (!missingPrefix && bm.first == blendStr)
						{
							layer._blendMode = bm.second;
							break;
						}
						if (missingPrefix && blendStr.find(bm.first.substr(6)) != std::string::npos)
						{
							layer._blendMode = bm.second;
							break;
						}
					}
				}

				bool scalefilter = false;
				int scaleFilterInt = 0;
				if (thisLayer->QueryIntAttribute("scaleFilter", &scaleFilterInt) == tinyxml2::XML_SUCCESS)
					layer._scaleFiltering = scaleFilterInt;
				if (thisLayer->QueryBoolAttribute("scaleFilter", &scalefilter) == tinyxml2::XML_SUCCESS)
					layer._scaleFiltering = scalefilter;

				thisLayer->QueryAttribute("alphaCutoff", &layer._alphaClip);

				const char* clipGuid = thisLayer->Attribute("clipID");
				if (clipGuid)
					layer._clipID = clipGuid;

				thisLayer->QueryAttribute("clipInvert", &layer._isClipInverted);
				thisLayer->QueryAttribute("clipToMultiple", &layer._clipToMultiple);
				if (layer._clipToMultiple)
				{
					auto clipIDElement = thisLayer->FirstChildElement("clipIDs");
					if (clipIDElement)
					{
						auto thisID = clipIDElement->FirstChildElement("id");

						while (thisID)
						{
							layer._clipIDs.push_back(thisID->GetText());
							thisID = thisID->NextSiblingElement("id");
						}
					}
				}

				layer._sprites[SP_IDLE]->setSmooth(layer._scaleFiltering);
				layer._sprites[SP_TALK]->setSmooth(layer._scaleFiltering);
				layer._sprites[SP_BLINK]->setSmooth(layer._scaleFiltering);
				layer._sprites[SP_TALKBLINK]->setSmooth(layer._scaleFiltering);

				thisLayer->QueryAttribute("isFolder", &layer._isFolder);

				const char* inFolder = thisLayer->Attribute("inFolder");
				if (inFolder)
					layer._inFolder = inFolder;

				auto folderContent = thisLayer->FirstChildElement("folderContent");
				if (folderContent)
				{
					auto thisID = folderContent->FirstChildElement("id");

					while (thisID)
					{
						layer._folderContents.push_back(thisID->GetText());
						thisID = thisID->NextSiblingElement("id");
					}
				}

				thisLayer = thisLayer->NextSiblingElement("layer");
			}

			if (!_mergingLayerSet)
			{
				root->QueryAttribute("globalScaleX", &_globalScale.x);
				root->QueryAttribute("globalScaleY", &_globalScale.y);
				root->QueryAttribute("globalPosX", &_globalPos.x);
				root->QueryAttribute("globalPosY", &_globalPos.y);
				root->QueryAttribute("globalRot", &_globalRot);

				root->QueryAttribute("statesPassThrough", &_statesPassThrough);
				root->QueryAttribute("statesHideUnaffected", &_statesHideUnaffected);
				root->QueryAttribute("statesIgnoreAxis", &_statesIgnoreStick);

				root->QueryAttribute("DisableRotationEffectFix", &_appConfig->_undoRotationEffectFix);

				auto globalTracking = root->FirstChildElement("GlobalTracking");
				if (globalTracking)
				{
					globalTracking->QueryBoolAttribute("followElliptical", &_globalTrackingMotion->_followElliptical);
					globalTracking->QueryAttribute("mouseNeutralX", &_globalTracking->_mouseNeutralPos.x);
					globalTracking->QueryAttribute("mouseNeutralY", &_globalTracking->_mouseNeutralPos.y);
					globalTracking->QueryAttribute("mouseAreaX", &_globalTracking->_mouseAreaSize.x);
					globalTracking->QueryAttribute("mouseAreaY", &_globalTracking->_mouseAreaSize.y);
					globalTracking->QueryAttribute("neutralFollowsWindow", &_globalTracking->_mouseNeutralFollowsWindow);

					globalTracking->QueryAttribute("trackingAxis", (int*)&_globalTracking->_trackingAxis);
					globalTracking->QueryAttribute("trackingDeadzone", &_globalTracking->_axisDeadzone);

					globalTracking->QueryAttribute("trackingAxisRangeHX", &_globalTracking->_axisRangeH.x);
					globalTracking->QueryAttribute("trackingAxisRangeHY", &_globalTracking->_axisRangeH.y);
					globalTracking->QueryAttribute("trackingAxisRangeVX", &_globalTracking->_axisRangeV.x);
					globalTracking->QueryAttribute("trackingAxisRangeVY", &_globalTracking->_axisRangeV.y);

					globalTracking->QueryAttribute("trackingSmooth", &_globalTrackingMotion->_trackingSmooth);
					globalTracking->QueryAttribute("trackingLimitX", &_globalTrackingMotion->_trackingMoveLimits.x);
					globalTracking->QueryAttribute("trackingLimitY", &_globalTrackingMotion->_trackingMoveLimits.y);
					globalTracking->QueryBoolAttribute("untrackedWhenHidden", &_globalTrackingMotion->_trackingOffWhenHidden);
					globalTracking->QueryAttribute("trackingRotLimitX", &_globalTrackingMotion->_trackingRotation.x);
					globalTracking->QueryAttribute("trackingRotLimitY", &_globalTrackingMotion->_trackingRotation.y);

					globalTracking->QueryAttribute("trackingSelect", (int*)&_globalTracking->_trackingSelect);
					if (_globalTracking->_trackingSelect == LayerInfo::TRACKINGSELECT_SPECIFIC)
					{
						if (const char* ctrlrName = globalTracking->Attribute("trackingControllerName"))
						{
							//if a controller name exists, use that and let the index be set later
							_globalTracking->_trackingJoystick.first = -1;
							_globalTracking->_trackingJoystick.second.name = ctrlrName;
							globalTracking->QueryAttribute("trackingControllerAlikeIdx", &_globalTracking->_trackingJoystick.second.alikeIdx);

						}
						else
						{
							//(old method) take the controller index and hope it's right
							globalTracking->QueryAttribute("trackingControllerID", &_globalTracking->_trackingJoystick.first);
						}
					}
					else
						_globalTracking->_trackingJoystick = { -1, GamePadID() };

					globalTracking->QueryAttribute("trackingScaleMode", (int*)&_globalTrackingMotion->_trackingScaleMode);
					globalTracking->QueryAttribute("trackingScaleHorizontalX", &_globalTrackingMotion->_trackingScaleHorizontal.x);
					globalTracking->QueryAttribute("trackingScaleHorizontalY", &_globalTrackingMotion->_trackingScaleHorizontal.y);
					globalTracking->QueryAttribute("trackingScaleVerticalX", &_globalTrackingMotion->_trackingScaleVertical.x);
					globalTracking->QueryAttribute("trackingScaleVerticalY", &_globalTrackingMotion->_trackingScaleVertical.y);
					globalTracking->QueryBoolAttribute("clampTrackingScale", &_globalTrackingMotion->_clampTrackingScale);
					globalTracking->QueryAttribute("trackingScaleClampX", &_globalTrackingMotion->_trackingScaleClamp.x);
					globalTracking->QueryAttribute("trackingScaleClampY", &_globalTrackingMotion->_trackingScaleClamp.y);
					globalTracking->QueryAttribute("trackingScaleAbsolute", &_globalTrackingMotion->_trackingScaleAbsolute);

					_appConfig->_globalMouseNeutral = _globalTracking->_mouseNeutralPos;
					_appConfig->_globalMouseNeutralFollows = _globalTracking->_mouseNeutralFollowsWindow;
					_appConfig->_globalMouseBounds = _globalTracking->_mouseAreaSize;
				}



				_globalPresets.clear();
			}

			auto canvasPresets = root->FirstChildElement("CanvasPresets");
			if (canvasPresets)
			{
				if (!_mergingLayerSet)
					canvasPresets->QueryAttribute("currentPreset", &_currentGlobalPreset);

				auto thisPresetElmt = canvasPresets->FirstChildElement("Preset");
				while (thisPresetElmt)
				{
					GlobalPreset thisPreset;
					if (const char* storedName = thisPresetElmt->Attribute("name"))
						thisPreset._name = storedName;

					if (_mergingLayerSet)
					{
						for(auto& ps : _globalPresets)
							if (ps._name == thisPreset._name)
							{
								thisPreset._name += " (" + _layerSetName + ")";
							}
					}

					thisPresetElmt->QueryAttribute("scaleX", &thisPreset._scale.x);
					thisPresetElmt->QueryAttribute("scaleY", &thisPreset._scale.y);
					thisPresetElmt->QueryAttribute("posX", &thisPreset._pos.x);
					thisPresetElmt->QueryAttribute("posY", &thisPreset._pos.y);
					thisPresetElmt->QueryAttribute("rot", &thisPreset._rot);

					_globalPresets.push_back(thisPreset);

					thisPresetElmt = thisPresetElmt->NextSiblingElement("Preset");
				}
			}

			auto hotkeys = root->FirstChildElement("hotkeys");
			if (!hotkeys)
			{
				_errorMessage = LangStr("lm.HotkeysError") + _loadingPath;
				logToFile(_appConfig, "Load Failed: " + _errorMessage);
				return;
			}

			if (!_mergingLayerSet)
				_states.clear();

			auto thisHotkey = hotkeys->FirstChildElement("hotkey");
			while (thisHotkey)
			{
				_states.emplace_back(StatesInfo());
				StatesInfo& hkey = _states.back();

				thisHotkey->QueryAttribute("enabled", &hkey._enabled);

				if (const char* storedName = thisHotkey->Attribute("name"))
					hkey._name = storedName;

				int key = -1;
				thisHotkey->QueryAttribute("key", &key);
				hkey._key = (sf::Keyboard::Key)key;

				key = -1;
				thisHotkey->QueryAttribute("scancode", &key);
				hkey._scancode = (sf::Keyboard::Scan::Scancode)key;

				thisHotkey->QueryAttribute("ctrl", &hkey._ctrl);
				thisHotkey->QueryAttribute("shift", &hkey._shift);
				thisHotkey->QueryAttribute("alt", &hkey._alt);
				thisHotkey->QueryAttribute("timeout", &hkey._timeout);
				thisHotkey->QueryAttribute("useTimeout", &hkey._useTimeout);

				thisHotkey->QueryAttribute("axis", (int*)(&hkey._jAxis));
				thisHotkey->QueryAttribute("btn", &hkey._jButton);
				thisHotkey->QueryAttribute("jpadID", &hkey._jPadID);
				thisHotkey->QueryAttribute("axisDir", &hkey._jDir);

				thisHotkey->QueryAttribute("mouseButton", &hkey._mouseButton);

				if (hkey._scancode != -1 || hkey._key != -1 || (hkey._jPadID != -1 && (hkey._jButton != -1 || hkey._jAxis != -1)))
					hkey._mouseButton = -1;

				hkey._activeType = StatesInfo::ActiveType::Toggle;
				bool toggle = true;
				thisHotkey->QueryAttribute("toggle", &toggle);
				if (!toggle)
					hkey._activeType = StatesInfo::ActiveType::Held;

				thisHotkey->QueryIntAttribute("activeType", (int*)(&hkey._activeType));
				thisHotkey->QueryIntAttribute("canTrigger", (int*)(&hkey._canTrigger));
				thisHotkey->QueryAttribute("threshold", &hkey._threshold);

				thisHotkey->QueryAttribute("schedule", &hkey._schedule);
				thisHotkey->QueryAttribute("interval", &hkey._intervalTime);
				thisHotkey->QueryAttribute("variation", &hkey._intervalVariation);

				auto thisLayerState = thisHotkey->FirstChildElement("state");
				int stateIdx = 0;
				while (thisLayerState)
				{
					std::string id;
					bool vis = true;
					int state = StatesInfo::NoChange;

					const char* stateguid = thisLayerState->Attribute("id");
					if (stateguid)
						id = stateguid;

					if (thisLayerState->QueryAttribute("visible", &vis) == tinyxml2::XML_SUCCESS)
					{
						state = (int)vis;
					}

					thisLayerState->QueryIntAttribute("state", &state);

					{
						std::scoped_lock lockState(_stateLocks[stateIdx]);
						hkey._layerStates[id] = (StatesInfo::State)state;
					}


					thisLayerState = thisLayerState->NextSiblingElement("state");
					++stateIdx;
				}

				auto thisTagState = thisHotkey->FirstChildElement("tagState");
				stateIdx = 0;
				while (thisTagState)
				{
					std::string tagId;
					bool vis = true;
					int state = StatesInfo::NoChange;

					const char* tagName = thisTagState->Attribute("tagId");
					if (tagName)
						tagId = tagName;

					if (tagId != "")
					{
						thisTagState->QueryIntAttribute("state", &state);

						{
							std::scoped_lock lockState(_stateLocks[stateIdx]);
							hkey._tagStates[tagId] = (StatesInfo::State)state;
						}
					}

					thisTagState = thisTagState->NextSiblingElement("tagState");
					++stateIdx;
				}



				thisHotkey = thisHotkey->NextSiblingElement("hotkey");
			}

			if (!_mergingLayerSet)
			{
				std::error_code ec = {};
				_fullLoadedXMLPath = fs::absolute(_loadingPath, ec).string();
				if (ec.value() != 0) logToFile(_appConfig, "LoadLayerSet: Failed to get absolute path for " + _loadingPath);
				_lastSavedLocation = _fullLoadedXMLPath;
				ec = {};
				_loadedXMLRelPath = fs::proximate(_fullLoadedXMLPath, _appConfig->_appLocation, ec).string();
				if (ec.value() != 0) logToFile(_appConfig, "LoadLayerSet: Failed to proximate path: " + _fullLoadedXMLPath);
				ec = {};
				_loadedXMLAbsDirectory = fs::absolute(_loadingPath).parent_path().string();
				if (ec.value() != 0) logToFile(_appConfig, "LoadLayerSet: Failed to get absolute path directory for  " + _loadingPath);

				ec = {};
				_loadedXMLRelDirectory = fs::proximate(_loadedXMLAbsDirectory, _appConfig->_appLocation).string();
				if (ec.value() != 0) logToFile(_appConfig, "LoadLayerSet: Failed to proximate path directory: " + _loadedXMLAbsDirectory);

				_layerSetName = fs::path(_loadingPath).filename().replace_extension("").string();

				UpdateWindowTitle();
			}

			for (auto& layer : _layers)
			{
				layer.CalculateLayerDepth();
			}

			logToFile(_appConfig, "Loaded Layer Set " + _loadingPath);
			_loadingPath = "";

			_loadingFinished = true;

			_mergingLayerSet = false;

			if(_appConfig->_unloadTimeoutEnabled)
				SetUnloadingTimer(_appConfig->_unloadTimeout);
			else
				SetUnloadingTimer(0);

		});

	return true;
}

void LayerManager::SetUnloadingTimer(int timer)
{
	if (_loadingFinished)
	{
		for (auto& l : _layers)
		{
			l.SetUnloadingTimer(timer);
		}
	}
}

void LayerManager::LayerInfo::SetUnloadingTimer(int timer)
{
	int ltimer = _pinLoaded ? 0 : timer;

	_sprites[SP_IDLE]->UnloadIfUnused(ltimer);
	_sprites[SP_TALK]->UnloadIfUnused(ltimer);
	_sprites[SP_BLINK]->UnloadIfUnused(ltimer);
	_sprites[SP_TALKBLINK]->UnloadIfUnused(ltimer);
	_sprites[SP_SCREAM]->UnloadIfUnused(ltimer);
}

/*
void LayerManager::HandleHotkey(const sf::Event& evt, bool keyDown)
{
	for (auto& l : _layers)
		if (l._renamePopupOpen)
			return;

	sf::Keyboard::Key key = evt.key.code;
	sf::Keyboard::Scan::Scancode scancode = evt.key.scancode;
	bool ctrl = evt.key.control;
	bool shift = evt.key.shift;
	bool alt = evt.key.alt;
	int mButton = (int)evt.mouseButton.button;

	auto axis = evt.joystickMove.axis;
	float jDir = evt.joystickMove.position;
	int jButton = evt.joystickButton.button;
	int jPadID = -1;
	if (evt.type == evt.JoystickMoved)
		jPadID = evt.joystickMove.joystickId;
	if (evt.type == evt.JoystickButtonPressed || evt.type == evt.JoystickButtonReleased)
		jPadID = evt.joystickButton.joystickId;

	float talkFactor = 0;
	if (_lastTalkMax > 0)
	{
		talkFactor = _lastTalkLevel / _lastTalkMax;
		talkFactor = pow(talkFactor, 0.5);
	}

	for (int h = 0; h < _states.size(); h++)
	{
		auto& stateInfo = _states[h];

		bool canTrigger = stateInfo._enabled;
		if (canTrigger && stateInfo._canTrigger != StatesInfo::CanTrigger::TRIGGER_ALWAYS)
		{
			if (stateInfo._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_TALKING)
				canTrigger &= talkFactor >= stateInfo._threshold;
			if (stateInfo._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_IDLE)
				canTrigger &= talkFactor < stateInfo._threshold;
		}
		if (!canTrigger)
			continue;

		float spamTimeout = 0.2;

		bool match = false;
		if ((evt.type == sf::Event::KeyPressed || evt.type == sf::Event::KeyReleased)
			&& (key != sf::Keyboard::Unknown && stateInfo._key == key) || (scancode != sf::Keyboard::Scan::Unknown && stateInfo._scancode == scancode)
			&& stateInfo._ctrl == ctrl && stateInfo._shift == shift && stateInfo._alt == alt)
			match = true;
		else if (evt.type == sf::Event::JoystickButtonPressed && stateInfo._jButton == jButton && stateInfo._jPadID == jPadID)
		{
			match = true;
			keyDown = true;
		}
		else if (evt.type == sf::Event::JoystickButtonReleased && stateInfo._jButton == jButton && stateInfo._jPadID == jPadID)
		{
			match = true;
			keyDown = false;
		}
		else if (ImGui::IsAnyItemHovered() == false && evt.type == sf::Event::MouseButtonPressed && stateInfo._mouseButton == mButton && stateInfo._mouseButton != -1)
		{
			match = true;
			keyDown = true;
		}
		else if (evt.type == sf::Event::MouseButtonReleased && stateInfo._mouseButton == mButton && stateInfo._mouseButton != -1)
		{
			match = true;
			keyDown = false;
		}
		else if (_statesIgnoreStick == false && evt.type == sf::Event::JoystickMoved && stateInfo._axisWasTriggered == false && stateInfo._jAxis == (int)axis && stateInfo._jPadID == jPadID)
		{
			if (keyDown && std::signbit(stateInfo._jDir) == std::signbit(jDir))
				match = true;
			else if (keyDown == false)
			{
				match = true;
				spamTimeout = 0;
			}
		}

		if (stateInfo._activeType == StatesInfo::Held)
			spamTimeout = 0;

		if (match && stateInfo._timer.getElapsedTime().asSeconds() > spamTimeout)
		{
			if (evt.type == sf::Event::JoystickMoved)
				stateInfo._axisWasTriggered = true;

			if (stateInfo._active && ((stateInfo._activeType == StatesInfo::Toggle && keyDown) || (stateInfo._activeType == StatesInfo::Held && !keyDown)))
			{
				stateInfo._keyIsHeld = false;
				// deactivate
				stateInfo._active = false;
				RemoveStateFromOrder(&stateInfo);
				stateInfo._timer.restart();
			}
			else if (!stateInfo._active && keyDown)
			{
				if (stateInfo._activeType == StatesInfo::Permanent)
				{
					std::scoped_lock lockState(_stateLocks[h]);

					// activate immediately & alter the default states
					for (auto& state : stateInfo._layerStates)
					{
						LayerInfo* layer = GetLayer(state.first);
						if (layer && state.second != StatesInfo::NoChange)
						{
							layer->_visible = state.second;
							const std::string& layerId = layer->_id;
							if (_defaultLayerStates.count(layerId))
								_defaultLayerStates[layerId] = state.second;
						}
					}
					// never "activates" because it can't be undone
					stateInfo._active = false;
				}
				else
				{
					if (stateInfo._activeType == StatesInfo::Held)
						stateInfo._keyIsHeld = true;

					// activate and add to stack
					SaveDefaultStates();

					{
						std::scoped_lock lockState(_stateLocks[h]);

						for (auto& state : stateInfo._layerStates)
						{
							LayerInfo* layer = GetLayer(state.first);
							if (layer && state.second != StatesInfo::NoChange)
							{
								layer->_visible = state.second;
							}
						}
					}

					AppendStateToOrder(&stateInfo);
					stateInfo._timer.restart();
					stateInfo._active = true;
					_statesTimer.restart();
				}
			}

			if (!_statesPassThrough && keyDown)
				break;
		}
		else
		{
			if (evt.type == sf::Event::JoystickMoved)
				stateInfo._axisWasTriggered = false;
		}
	}

	return;
}
*/

void LayerManager::CheckHotkeys()
{
	if (_loadingFinished == false)
		return;

	for (auto& l : _layers)
		if (l._renamePopupOpen)
			return;

	float talkFactor = 0;
	if (_lastTalkMax > 0)
	{
		talkFactor = _lastTalkLevel / _lastTalkMax;
		talkFactor = pow(talkFactor, 0.5);
	}

	bool ctrl = sf::Keyboard::isKeyPressed(sf::Keyboard::LControl) || sf::Keyboard::isKeyPressed(sf::Keyboard::RControl);
	bool alt = sf::Keyboard::isKeyPressed(sf::Keyboard::LAlt) || sf::Keyboard::isKeyPressed(sf::Keyboard::RAlt);
	bool shift = sf::Keyboard::isKeyPressed(sf::Keyboard::LShift) || sf::Keyboard::isKeyPressed(sf::Keyboard::RShift);

	//clear out any get status requests first
	if (_appConfig->_listenHTTP && _appConfig->_webSocket != nullptr)
	{
		WebSocket::QueueItem qItem = _appConfig->_webSocket->QueueFront();
		while (qItem.getStatus)
		{
			std::vector<WebSocket::QueueItem> response;

			for (int h = 0; h < _states.size(); h++)
			{
				StatesInfo& stateInfo = _states[h];
				if (qItem.stateId != "")
				{
					bool match = qItem.stateId == std::to_string(h);
					match |= qItem.stateId == stateInfo._name;

					if (match)
					{
						response.push_back({ stateInfo._name, stateInfo._active });
						break;
					}
				}
				else
					response.push_back({ stateInfo._name, stateInfo._active });
			}

			_appConfig->_webSocket->sendStatus(response);

			_appConfig->_webSocket->PopQueueFront();
			qItem = _appConfig->_webSocket->QueueFront();
		}
	}

	for (int h = 0; h < _states.size(); h++)
	{
		bool keyDown = false;
		float spamTimeout = 0.2;
		bool changed = false;

		StatesInfo& stateInfo = _states[h];

		// Check websocket
		if (_appConfig->_listenHTTP && _appConfig->_webSocket != nullptr)
		{
			WebSocket::QueueItem qItem = _appConfig->_webSocket->QueueFront();

			bool match = qItem.stateId == std::to_string(h);
			match |= qItem.stateId == stateInfo._name;

			if (match)
			{
				if (qItem.activeState == 1)
				{
					keyDown = true;
					if (stateInfo._activeType == StatesInfo::Held && stateInfo._enabled)
					{
						stateInfo._alternateHeld = true;
					}
				}
				else
				{
					keyDown = false;
					if (stateInfo._activeType == StatesInfo::Held && stateInfo._enabled)
					{
						stateInfo._alternateHeld = false;
					}
				}

				if ((stateInfo._wasTriggered != keyDown) && stateInfo._enabled)
					changed = true;

				_appConfig->_webSocket->PopQueueFront();
			}
			else if (_appConfig->_webSocket->hasQueue())
			{
				bool anyMatched = false;
				// check if the id or name matches any state
				for (int checkState = 0; checkState < _states.size(); checkState++)
				{
					bool checkMatch = qItem.stateId == std::to_string(checkState);
					checkMatch |= qItem.stateId == _states[checkState]._name;

					if (checkMatch)
					{
						anyMatched = true;
						// Leave it in the queue until we loop to that state
						break;
					}
				}

				// pop this request if it matched no states
				if (!anyMatched)
					_appConfig->_webSocket->PopQueueFront();
			}

			if (stateInfo._activeType == StatesInfo::Held && stateInfo._alternateHeld)
			{
				keyDown = true;
			}
		}

		bool canTrigger = stateInfo._enabled;
		if (canTrigger && stateInfo._canTrigger != StatesInfo::CanTrigger::TRIGGER_ALWAYS)
		{
			if (stateInfo._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_TALKING)
				canTrigger &= talkFactor >= stateInfo._threshold;
			if (stateInfo._canTrigger == StatesInfo::CanTrigger::TRIGGER_WHILE_IDLE)
				canTrigger &= talkFactor < stateInfo._threshold;
		}
		if (!canTrigger)
			continue;

		bool codePressed = stateInfo._key != -1 && sf::Keyboard::isKeyPressed(stateInfo._key);
		bool scanPressed = stateInfo._scancode != -1 && sf::Keyboard::isKeyPressed(stateInfo._scancode);

		if ((codePressed || scanPressed)
			&& stateInfo._ctrl == ctrl && stateInfo._shift == shift && stateInfo._alt == alt)
		{
			if (stateInfo._wasTriggered == false)
				changed = true;
			keyDown = true;
		}
		else if (stateInfo._jPadID != -1 && stateInfo._jButton != -1 && GamePad::isButtonPressed(stateInfo._jPadID, stateInfo._jButton))
		{
			if (stateInfo._wasTriggered == false)
				changed = true;
			keyDown = true;
		}
		else if (stateInfo._mouseButton != -1 && sf::Mouse::isButtonPressed((sf::Mouse::Button)stateInfo._mouseButton))
		{
			if (ImGui::IsAnyItemHovered() == false)
			{
				if (stateInfo._wasTriggered == false)
					changed = true;
				keyDown = true;
			}
		}
		else if (stateInfo._jPadID != -1 && _statesIgnoreStick == false && stateInfo._jAxis != -1)
		{
			float jDir = GamePad::getAxisPosition(stateInfo._jPadID, (sf::Joystick::Axis)stateInfo._jAxis);
			if (Abs(jDir) > 30 && std::signbit(jDir) == std::signbit(stateInfo._jDir))
			{
				if (stateInfo._wasTriggered == false)
					changed = true;
				keyDown = true;
			}
		}

		if (stateInfo._wasTriggered == true && keyDown == false)
			changed = true;			

		if (stateInfo._activeType == StatesInfo::Held)
			spamTimeout = 0;

		stateInfo._wasTriggered = keyDown;

		if (changed && stateInfo._timer.getElapsedTime().asSeconds() > spamTimeout)
		{
			if (stateInfo._active && ((stateInfo._activeType == StatesInfo::Toggle && keyDown) || (stateInfo._activeType == StatesInfo::Held && !keyDown)))
			{
				stateInfo._keyIsHeld = false;
				stateInfo._timer.restart();

				if (stateInfo._activeType == StatesInfo::Toggle
					|| (stateInfo._activeType == StatesInfo::Held &&
								((stateInfo._useTimeout == true) && stateInfo._timer.getElapsedTime().asSeconds() > stateInfo._timeout)
						||	(stateInfo._useTimeout == false)
						)
					)
				{
					// deactivate
					stateInfo._active = false;
					RemoveStateFromOrder(&stateInfo);

					//BREAK here to force a new frame update before modifying any more states
					break;
				}

				
			}
			else if (keyDown)
			{
				if (stateInfo._activeType == StatesInfo::Permanent)
				{
					std::scoped_lock lockState(_stateLocks[h]);

					// activate immediately & alter the default states
					for (auto& state : stateInfo._layerStates)
					{
						LayerInfo* layer = GetLayer(state.first);
						if (layer && state.second != StatesInfo::NoChange)
						{
							layer->_visible = state.second;
							const std::string& layerId = layer->_id;
							if (_defaultLayerStates.count(layerId))
								_defaultLayerStates[layerId] = state.second;
						}
					}
					for (auto& tagState : stateInfo._tagStates)
					{
						bool exists = _tagList.count(tagState.first) > 0;
						if (exists && tagState.second != StatesInfo::NoChange)
						{
							_tagList[tagState.first] = tagState.second;
							_tagDefaults[tagState.first] = tagState.second;
						}
					}
					// never "activates" because it can't be undone
					stateInfo._active = false;
				}
				else
				{
					if (stateInfo._activeType == StatesInfo::Held)
						stateInfo._keyIsHeld = true;

					if (!stateInfo._active)
					{
						// activate and add to stack
						SaveDefaultStates();

						{
							std::scoped_lock lockState(_stateLocks[h]);
							for (auto& state : stateInfo._layerStates)
							{
								LayerInfo* layer = GetLayer(state.first);
								if (layer && state.second != StatesInfo::NoChange)
								{
									layer->_visible = state.second;
								}
							}
						}

						AppendStateToOrder(&stateInfo);
						stateInfo._timer.restart();
						stateInfo._active = true;
						_statesTimer.restart();
					}
					else if (stateInfo._activeType == StatesInfo::Held)
					{
						stateInfo._timer.restart();
						stateInfo._active = true;
					}
					
				}
			}

			if (!_statesPassThrough && keyDown)
				break;
		}
	}

	return;
}

void LayerManager::ResetStates()
{
	if (!AnyStateActive())
		return;

	for (auto& hkey : _states)
		hkey._active = false;

	for (auto& l : _layers)
	{
		if (_defaultLayerStates.count(l._id))
			l._visible = _defaultLayerStates[l._id];
	}
}

void LayerManager::Init(AppConfig* appConf, UIConfig* uiConf)
{
	_appConfig = appConf;
	_uiConfig = uiConf;
	if (_appConfig)
	{
		_textureMan = &_appConfig->_textureMan;
		_textureMan->LoadIcons(_appConfig->_appLocation);

		_resetIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_RESET);
		_emptyIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_EMPTY);
		_animIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_ANIM);
		_upIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_UP);
		_dnIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_DN);
		_editIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_EDIT);
		_delIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_DEL);
		_dupeIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_DUPE);
		_newFileIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_NEWFILE);
		_openFileIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_OPEN);
		_saveIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_SAVE);
		_saveAsIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_SAVEAS);
		_makePortableIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_MAKEPORTABLE);
		_reloadIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_RELOAD);
		_newLayerIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_NEWLAYER);
		_newFolderIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_NEWFOLDER);
		_statesIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_STATES);
		_plusIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_PLUS);
		_moveIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_MOVE);
		_dropIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_DROP);

		_filterOnIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_FILTER_ON);
		_filterOffIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_FILTER_OFF);

		_lockOpenIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_LOCK_OPEN);
		_lockClosedIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_LOCK_CLOSED);
		_eyeOpenIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_EYE_OPEN);
		_eyeClosedIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_EYE_CLOSED);

		_pinIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_PIN);
		_pinOffIcon = _appConfig->_textureMan.GetIcon(TextureManager::ICON_PIN_OFF);
	}

	_globalTracking = std::make_unique<LayerInfo::TrackingSettings>();
	_globalTrackingMotion = std::make_unique<LayerInfo::TrackingMotion>();
}

void LayerManager::DrawStatesGUI()
{
	float uiScale = _appConfig->scalingFactor;
	float windowSize = 400 * uiScale;

	if (_statesMenuOpen != _oldStatesMenuOpen)
	{
		_oldStatesMenuOpen = _statesMenuOpen;

		if (_statesMenuOpen)
		{
			if (_appConfig->_menuWindow.isOpen())
			{
				ImVec2 wSize = ImGui::GetWindowSize();

				ImGui::SetNextWindowPos({ wSize.x / 2 - windowSize / 2, wSize.y / 2 - windowSize / 2 });
			}
			else
			{
				ImGui::SetNextWindowPos({ _appConfig->_scrW / 2 - windowSize / 2, _appConfig->_scrH / 2 - windowSize / 2 });
			}
			ImGui::SetNextWindowSize({ windowSize, windowSize });
			ImGui::OpenPopup(LangCStr("states.PopupTitle"));
		}
	}

	auto& style = ImGui::GetStyle();

	if (ImGui::BeginPopupModal(LangCStr("states.PopupTitle"), &_statesMenuOpen))
	{

		ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_Text);
		sf::Color btnColor = { sf::Uint8(255 * col.x), sf::Uint8(255 * col.y), sf::Uint8(255 * col.z) };

		ImGui::Columns(2, 0, false);
		ImGui::Checkbox(LangCStr("states.PassThrough"), &_statesPassThrough);
		ToolTip(LangCStr("states.PassThroughTT"), &_appConfig->_hoverTimer);
		ImGui::NextColumn();
		ImGui::Checkbox(LangCStr("states.HideNoChange"), &_statesHideUnaffected);
		ToolTip(LangCStr("states.HideNoChangeTT"), &_appConfig->_hoverTimer);
		ImGui::NextColumn();
		ImGui::Checkbox(LangCStr("states.IgnoreAxis"), &_statesIgnoreStick);
		ToolTip(LangCStr("states.IgnoreAxisTT"), &_appConfig->_hoverTimer);
		ImGui::Columns();

		if (ImGui::Button(LangCStr("states.Add")))
		{
			_states.push_back(StatesInfo());
			for (auto& l : _layers)
			{
				std::scoped_lock lockState(_stateLocks[_states.size()-1]);
				_states.back()._layerStates[l._id] = StatesInfo::NoChange;
			}
		}
		ToolTip(LangCStr("states.AddTT"), &_appConfig->_hoverTimer);

		bool anyTableDrawn = false;

		int stateIdx = 0;
		while (stateIdx < _states.size())
		{
			auto& state = _states[stateIdx];

			std::string keyName = "";
			if (state._scancode != sf::Keyboard::Scan::Unknown)
			{
				if (g_scancode_names.count(state._scancode))
					keyName = g_scancode_names[state._scancode];
				else
					keyName = sf::Keyboard::getDescription(state._scancode);
			}
			else if (state._key != sf::Keyboard::Unknown)
				keyName = g_key_names[state._key];

			bool noKey = state._key == sf::Keyboard::Unknown && state._scancode == sf::Keyboard::Scan::Unknown;

			if (noKey)
			{
				if (state._awaitingHotkey)
					keyName = "---";
				else if (state._jButton != -1)
					keyName = LangCStr("states.JoystickBtn") + std::to_string(state._jButton);
				else if (state._jDir != 0.f && state._jAxis != -1)
					keyName = LangCStr("states.JoystickAxis") + g_axis_names[(sf::Joystick::Axis)state._jAxis] + ((state._jDir > 0) ? "+" : "-");
				else if (state._mouseButton != -1)
					keyName = LangCStr("states.MouseBtn") + std::to_string(state._mouseButton);
				else if (state._schedule)
					keyName = "";
				else
					keyName = LangCStr("states.NoHotkey");
			}
			if (state._alt)
				keyName = LangCStr("states.Alt") + keyName;
			if (state._shift)
				keyName = LangCStr("states.Shift") + keyName;
			if (state._ctrl)
				keyName = LangCStr("states.Ctrl") + keyName;

			std::string name;
			if (state._name == "")
			{
				// Generate a name from the actions
				name = keyName;

				if (state._schedule)
				{
					std::stringstream ss;

					if (name != "")
						ss << ", ";

					if (state._intervalVariation > 0)
						ss << std::fixed << std::setprecision(1) << state._intervalTime - state._intervalVariation
						<< " - " << state._intervalTime + state._intervalVariation << LangCStr("states.SecondInterval");
					else
						ss << std::fixed << std::setprecision(1) << state._intervalTime << LangCStr("states.SecondInterval");

					name += ss.str();
				}
			}
			else
				name = state._name;

			float contentWidth = ImGui::GetWindowContentRegionMax().x;

			ImVec2 headerTxtPos = { ImGui::GetCursorPosX() + ImGui::GetFrameHeight(), ImGui::GetCursorPosY() + 3 };
			ImVec2 delButtonPos = { ImGui::GetCursorPosX() + (contentWidth - ImGui::GetFrameHeightWithSpacing()*2.2f), ImGui::GetCursorPosY() };
			ImVec2 dupeButtonPos = { delButtonPos.x - ImGui::GetFrameHeightWithSpacing(), delButtonPos.y };
			ImVec2 renameButtonPos = { dupeButtonPos.x - ImGui::GetFrameHeightWithSpacing(), dupeButtonPos.y };
			ImVec2 enableButtonPos = { renameButtonPos.x - ImGui::GetFrameHeightWithSpacing(), renameButtonPos.y };


			ImGui::PushID('id' + stateIdx); {

				auto disabledCol = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);

				auto col = ImGui::GetStyleColorVec4(ImGuiCol_Header);
				if (state._active)
					col = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
				if (state._enabled == false)
					col = disabledCol;
				ImGui::PushStyleColor(ImGuiCol_Header, col);
				if (ImGui::CollapsingHeader("", ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_AllowOverlap))
				{

					ImGui::PopStyleColor();

					if (_appConfig->_listenHTTP)
					{
						DrawHTTPCopyHelpers(state, disabledCol, stateIdx);
					}


					ImGui::BeginTable("##stateOptions", 3, ImGuiTableFlags_SizingStretchSame);

					ImGui::TableSetupColumn("##hotkey");
					ImGui::TableSetupColumn("##labels");
					ImGui::TableSetupColumn("##controls");

					ImGui::TableNextColumn();

					std::string btnName = keyName;
					if (noKey && state._jButton == -1 && state._jPadID == -1 && state._mouseButton == -1)
						btnName = LangCStr("states.ClickRecord");
					if (state._awaitingHotkey)
						btnName = LangCStr("states.PressKey");
					ImGui::PushID("recordKeyBtn"); {
						if (ImGui::Button(btnName.c_str(), { -1 ,ImGui::GetFrameHeight() * 2 }) && !_waitingForHotkey)
						{
							_pendingKey = sf::Keyboard::Unknown;
							_pendingKeyScan = sf::Keyboard::Scan::Unknown;
							_pendingCtrl = false;
							_pendingShift = false;
							_pendingAlt = false;

							_pendingJAxis = sf::Joystick::Axis::X;
							_pendingJDir = 0.f;
							_pendingJButton = -1;
							_pendingJPadID = -1;

							_pendingMouseButton = -1;

							_waitingForHotkey = true;
							state._awaitingHotkey = true;
						}
						ToolTip(LangCStr("states.ClickRecordTT"), &_appConfig->_hoverTimer);

						if (ImGui::Button(LangCStr("states.Clear"), { -1 ,ImGui::GetFrameHeight() * 1 }))
						{
							state._jDir = 0.f;
							state._jButton = -1;
							state._jAxis = -1;
							state._key = sf::Keyboard::Unknown;
							state._scancode = sf::Keyboard::Scan::Unknown;
							state._jPadID = -1;

							state._ctrl = false;
							state._shift = false;
							state._alt = false;

							state._mouseButton = -1;

							_waitingForHotkey = false;
							state._awaitingHotkey = false;
						}
						ToolTip(LangCStr("states.ClearTT"), &_appConfig->_hoverTimer);

					}ImGui::PopID();

					if (state._awaitingHotkey && _waitingForHotkey)
					{
						state._ctrl = _pendingCtrl;
						state._shift = _pendingShift;
						state._alt = _pendingAlt;

						//reset them all first
						state._jDir = 0.f;
						state._jButton = -1;
						state._key = sf::Keyboard::Unknown;
						state._scancode = sf::Keyboard::Scan::Unknown;
						state._jAxis = -1;
						state._jPadID = -1;
						state._mouseButton = -1;

						bool set = false;
						if (_pendingMouseButton != -1)
						{
							state._mouseButton = _pendingMouseButton;
							set = true;
						}
						if (_pendingKeyScan != sf::Keyboard::Scan::Unknown)
						{
							state._scancode = _pendingKeyScan;
							set = true;
						}
						else if (_pendingKey != sf::Keyboard::Unknown)
						{
							state._key = _pendingKey;
							set = true;
						}
						else if (_pendingJDir != 0.f && _pendingJPadID != -1)
						{
							state._jDir = _pendingJDir;
							state._jAxis = _pendingJAxis;
							state._jPadID = _pendingJPadID;
							set = true;
						}
						else if (_pendingJButton != -1 && _pendingJPadID != -1)
						{
							state._jButton = _pendingJButton;
							state._jPadID = _pendingJPadID;
							set = true;
						}

						if (set)
						{
							_waitingForHotkey = false;
							state._awaitingHotkey = false;
						}
					}

					bool showScheduleControls = state._schedule && state._activeType != StatesInfo::Permanent;

					ImGui::TableNextColumn();

					ImGui::AlignTextToFramePadding();
					ImGui::Text(LangCStr("states.ActiveType"));

					ImGui::AlignTextToFramePadding();
					ImGui::Text(LangCStr("states.CanTrigger"));

					if (state._canTrigger != StatesInfo::CanTrigger::TRIGGER_ALWAYS)
					{
						ImGui::AlignTextToFramePadding();
						ImGui::Text(LangCStr("states.Threshold"));
					}

					float timeoutpos = ImGui::GetCursorPosY();
					bool whileHeld = state._activeType == StatesInfo::Held;
					bool timeoutActive = state._useTimeout || state._schedule;
					if (state._activeType != StatesInfo::Permanent)
					{
						if (whileHeld && state._schedule)
						{
							ImGui::PushItemWidth(-1);
							if (ImGui::BeginCombo("##TimeoutType", state._useTimeout ? LangCStr("states.Hold") : LangCStr("states.Timeout")))
							{
								if (ImGui::Selectable(LangCStr("states.Hold", true), state._useTimeout))
									state._useTimeout = true;
								ToolTip(LangCStr("states.HoldTimeTT"), &_appConfig->_hoverTimer);

								if (ImGui::Selectable(LangCStr("states.Timeout", true), !state._useTimeout))
									state._useTimeout = false;
								ToolTip(LangCStr("states.TimeoutTT"), &_appConfig->_hoverTimer);

								ImGui::EndCombo();
							}
						}
						else
						{
							if (ImGui::Checkbox(whileHeld ? LangCStr("states.HoldTime") : LangCStr("states.Timeout"), &timeoutActive) && !state._schedule)
							{
								state._useTimeout = timeoutActive;
							}
							if (whileHeld)
								ToolTip(LangCStr("states.HoldTimeTT"), &_appConfig->_hoverTimer);
							else
								ToolTip(LangCStr("states.TimeoutTT2"), &_appConfig->_hoverTimer);
						}

						ImGui::Checkbox(LangCStr("states.Schedule"), &state._schedule);
						ToolTip(LangCStr("states.ScheduleTT"), &_appConfig->_hoverTimer);
					}

					ImGui::TableNextColumn();

					ImGui::PushItemWidth(-1);
					if (ImGui::BeginCombo("##ActiveType", LangCStr(g_activeTypeNames[state._activeType])))
					{
						for (int atype = 0; atype < g_activeTypeNames.size(); atype++)
						{
							if (ImGui::Selectable(LangCStr(g_activeTypeNames[atype]), state._activeType == atype))
								state._activeType = (StatesInfo::ActiveType)atype;
						}
						ImGui::EndCombo();
					}
					ImGui::PopItemWidth();
					ToolTip(LangCStr("states.ActiveTypeTT"), &_appConfig->_hoverTimer);

					ImGui::PushItemWidth(-1);
					if (ImGui::BeginCombo("##CanTrigger", LangCStr(g_canTriggerNames[state._canTrigger])))
					{
						for (int trigType = 0; trigType < g_canTriggerNames.size(); trigType++)
						{
							if (ImGui::Selectable(LangCStr(g_canTriggerNames[trigType]), state._canTrigger == trigType))
								state._canTrigger = (StatesInfo::CanTrigger)trigType;
						}
						ImGui::EndCombo();
					}
					ImGui::PopItemWidth();
					ToolTip(LangCStr("states.TriggerTypeTT"), &_appConfig->_hoverTimer);

					if (state._canTrigger != StatesInfo::CanTrigger::TRIGGER_ALWAYS)
					{
						ImGui::PushItemWidth(-1);
						FloatSliderDrag("##Threshold", &state._threshold, 0.0, 1.0, "%.3f", 0, _uiConfig->_numberEditType);
					}

					if (state._activeType != StatesInfo::Permanent)
					{
						ImGui::SetCursorPosY(timeoutpos);
						if (timeoutActive)
						{
							ImGui::PushItemWidth(-1);
							FloatSliderDrag("##timeoutSlider", &state._timeout, 0.0, 30.0, "%.1f s", ImGuiSliderFlags_Logarithmic, _uiConfig->_numberEditType);
							ToolTip(LangCStr("states.TimeSliderTT"), &_appConfig->_hoverTimer, true);
						}
					}


					if (showScheduleControls)
					{
						ImGui::TableNextRow();

						ImGui::TableSetColumnIndex(1);

						ImGui::AlignTextToFramePadding();
						ImGui::Text(LangCStr("states.Interval"));

						ImGui::AlignTextToFramePadding();
						ImGui::Text(LangCStr("states.Variation"));

						ImGui::TableNextColumn();

						FloatSliderDrag("##Interval", &state._intervalTime, 0.0, 30.0, "%.1f s", ImGuiSliderFlags_Logarithmic, _uiConfig->_numberEditType);
						ToolTip(LangCStr("states.IntervalTT"), &_appConfig->_hoverTimer, true);
						FloatSliderDrag("##Variation", &state._intervalVariation, 0.0, 30.0, "%.1f s", ImGuiSliderFlags_Logarithmic, _uiConfig->_numberEditType);
						ToolTip(LangCStr("states.VariationTT"), &_appConfig->_hoverTimer, true);
					}

					ImGui::EndTable();


					ImGui::Separator();

					float tableHeight = (200.f * uiScale) + _statesMenuLeftoverSpace;

					if (ImGui::BeginTabBar("StateAffectTabs"))
					{
						if (ImGui::BeginTabItem(LangCStr("lm.Layers")))
						{
							if (ImGui::BeginTable("hotkeystates", 4, ImGuiTableFlags_BordersV | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, { 0.0f, tableHeight }))
							{
								anyTableDrawn = true;

								ImGui::TableSetupColumn(LangCStr("states.LayerName"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthStretch);
								ImGui::TableSetupColumn(LangCStr("states.Show"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupColumn(LangCStr("states.Hide"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupColumn(LangCStr("states.NoChange"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupScrollFreeze(0, 1);
								ImGui::TableHeadersRow();

								int layerIdx = 0;
								for (auto& l : _layers)
								{
									{
										std::scoped_lock lockState(_stateLocks[stateIdx]);
										if (state._layerStates.count(l._id) == 0)
											state._layerStates[l._id] = StatesInfo::NoChange;
									}

									if (_statesHideUnaffected && state._layerStates[l._id] == StatesInfo::NoChange)
										continue;

									bool customColor = l._layerColor != ImVec4(0, 0, 0, 0);
									if (customColor)
									{
										ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, l._layerColor);
										ImGui::PushStyleColor(ImGuiCol_TableRowBg, l._layerColor * 0.8);
									}

									ImGui::PushID(l._id.c_str()); {

										ImGui::TableNextColumn();

										ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_BorderShadow);

										//if (++layerIdx % 2)
										//	ImGui::DrawRectFilled(sf::FloatRect(0, 0, 400, 20), toSFColor(col));

										ImGui::AlignTextToFramePadding();
										ImGui::Text(ANSIToUTF8(l._name).c_str());

										{
											std::scoped_lock lockState(_stateLocks[stateIdx]);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##Show", (int*)&state._layerStates[l._id], (int)StatesInfo::Show);
											ToolTip(LangCStr("states.ShowTT"), &_appConfig->_hoverTimer);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##Hide", (int*)&state._layerStates[l._id], (int)StatesInfo::Hide);
											ToolTip(LangCStr("states.HideTT"), &_appConfig->_hoverTimer);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##NoChange", (int*)&state._layerStates[l._id], (int)StatesInfo::NoChange);
											ToolTip(LangCStr("states.NoChangeTT"), &_appConfig->_hoverTimer);
										}

									}ImGui::PopID();

									ImGui::TableNextRow();

									if (customColor)
										ImGui::PopStyleColor(2);
								}

								ImGui::EndTable();
							}
						
							ImGui::EndTabItem();
						}
						ToolTip(LangCStr("states.LayerTabTT"), &_appConfig->_hoverTimer);

						if (ImGui::BeginTabItem(LangCStr("lm.Tags")))
						{
							if (ImGui::BeginTable("hotkeystates", 4, ImGuiTableFlags_BordersV | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, { 0.0f, tableHeight }))
							{
								anyTableDrawn = true;

								ImGui::TableSetupColumn(LangCStr("states.TagName"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthStretch);
								ImGui::TableSetupColumn(LangCStr("states.Show"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupColumn(LangCStr("states.Hide"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupColumn(LangCStr("states.NoChange"), ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed);
								ImGui::TableSetupScrollFreeze(0, 1);
								ImGui::TableHeadersRow();

								int layerIdx = 0;
								for (auto& t : _tagList)
								{
									auto& tagName = t.first;
									{
										std::scoped_lock lockState(_stateLocks[stateIdx]);
										if (state._tagStates.count(tagName) == 0)
											state._tagStates[tagName] = StatesInfo::NoChange;
									}

									ImGui::PushID(tagName.c_str()); {

										ImGui::TableNextColumn();

										ImVec4 col = ImGui::GetStyleColorVec4(ImGuiCol_BorderShadow);

										ImGui::AlignTextToFramePadding();
										ImGui::Text(ANSIToUTF8(tagName).c_str());

										{
											std::scoped_lock lockState(_stateLocks[stateIdx]);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##Show", (int*)&state._tagStates[tagName], (int)StatesInfo::Show);
											ToolTip(LangCStr("states.ShowTagTT"), &_appConfig->_hoverTimer);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##Hide", (int*)&state._tagStates[tagName], (int)StatesInfo::Hide);
											ToolTip(LangCStr("states.HideTagTT"), &_appConfig->_hoverTimer);

											ImGui::TableNextColumn();
											ImGui::RadioButton("##NoChange", (int*)&state._tagStates[tagName], (int)StatesInfo::NoChange);
											ToolTip(LangCStr("states.NoChangeTagTT"), &_appConfig->_hoverTimer);
										}

									}ImGui::PopID();

									ImGui::TableNextRow();
								}

								ImGui::EndTable();
							}

							ImGui::EndTabItem();
						}
						ToolTip(LangCStr("states.TagTabTT"), &_appConfig->_hoverTimer);

						ImGui::EndTabBar();
					}
				}
				else
					ImGui::PopStyleColor();

				ImVec2 endHeaderPos = ImGui::GetCursorPos();

				if (state._renaming)
				{
					headerTxtPos.y -= 3;
					ImGui::SetCursorPos(headerTxtPos);
					char inputStr[MAX_PATH] = {};
					ANSIToUTF8(state._name).copy(inputStr, MAX_PATH);
					ImGui::SetKeyboardFocusHere();
					if (ImGui::InputText("##rename", inputStr, MAX_PATH, ImGuiInputTextFlags_AutoSelectAll))
					{
						state._name = UTF8ToANSI(inputStr);
					}
					if (ImGui::IsItemDeactivatedAfterEdit()
						|| (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsItemHovered() == false))
					{
						state._renaming = false;
					}
				}
				else
				{
					if (_appConfig->_listenHTTP)
					{
						name = "[" + std::to_string(stateIdx) + "] " + name;
					}

					ImGui::SetCursorPos(headerTxtPos);
					ImGui::Text(ANSIToUTF8(name).c_str());
				}

				ImVec2 btnSize = { 17 * uiScale, 17 * uiScale };

				ImGui::SetCursorPos(delButtonPos);
				ImGuiStyle& style = ImGui::GetStyle();
				PushDeleteStyle();
				if (ImGui::Button(LangCStr("common.Delete")))
				{
					RemoveStateFromOrder(&state);
					_states.erase(_states.begin() + stateIdx);
				}
				PopDeleteStyle();
				ToolTip(LangCStr("states.DeleteTT"), &_appConfig->_hoverTimer);


				ImGui::SetCursorPos(enableButtonPos);
				ImGui::Checkbox("##enableState", &state._enabled);
				ToolTip(LangCStr("states.EnableTT"), &_appConfig->_hoverTimer);

				ImGui::SetCursorPos(dupeButtonPos);
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });
				if (ImGui::ImageButton("dupeBtn", *_dupeIcon, toSFVector(btnSize), sf::Color::Transparent, btnColor))
				{
					_states.push_back(state);
					if(_states.back()._name != "")
						_states.back()._name += LangCStr("common.CopySuffix");
				}
				ImGui::PopStyleVar();

				ImGui::SetCursorPos(renameButtonPos);
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });
				if (ImGui::ImageButton("renameBtn", *_editIcon, toSFVector(btnSize), sf::Color::Transparent, btnColor))
				{
					state._renaming = !state._renaming;
				}
				ImGui::PopStyleVar();

				ImGui::SetCursorPos(endHeaderPos);

			}ImGui::PopID();

			if (stateIdx >= _states.size())
				break;

			stateIdx++;
		}

		if (anyTableDrawn)
		{
			float curPos = ImGui::GetCursorPosY();
			float popupHeight = ImGui::GetWindowHeight();
			float space = popupHeight - curPos;
			if (space > _statesMenuLeftoverSpace)
				_statesMenuLeftoverSpace = space;
		}
		else
		{
			_statesMenuLeftoverSpace = 0;
		}

		ImGui::EndPopup();
	}
}

void LayerManager::PopDeleteStyle()
{
	ImGui::PopStyleColor(4);
}

ImVec4 LayerManager::PushDeleteStyle()
{
	ImGui::PushStyleColor(ImGuiCol_Button, { 0.5,0.1,0.1,1.0 });
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, { 0.8,0.2,0.2,1.0 });
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, { 0.8,0.4,0.4,1.0 });
	ImGui::PushStyleColor(ImGuiCol_Text, { 255.f / 255,200.f / 255,170.f / 255, 1.f });

	return ImVec4(255.f / 255, 200.f / 255, 170.f / 255, 1.f);
}

void LayerManager::DrawHTTPCopyHelpers(LayerManager::StatesInfo& state, ImVec4& disabledCol, int stateIdx)
{
	ImGui::TextColored(disabledCol, state._webRequest.c_str());

	bool optionChanged = false;
	ImGui::PushID(&state); {
		if (ImGui::BeginTable("##urlCopy", 3, ImGuiTableFlags_SizingStretchSame))
		{
			ImGui::TableSetupColumn("");
			ImGui::TableSetupColumn("");
			ImGui::TableSetupColumn("copybtn", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize(LangCStr("states.HTTPCopy")).x + ImGui::GetStyle().ItemSpacing.x * 2);

			ImGui::TableNextColumn();
			optionChanged = SwapButtons("", {
							{
								LangCStr("states.HTTPTrigger"),
								LangCStr("states.HTTPTriggerTT"),
								1
							},
							{
								LangCStr("states.HTTPStop"),
								LangCStr("states.HTTPStopTT"),
								0
							},
				}, state._webRequestActive, &_appConfig->_hoverTimer, false);

			ImGui::TableNextColumn();
			optionChanged |= SwapButtons("", {
							{
								LangCStr("states.HTTPName"),
								LangCStr("states.HTTPNameTT"),
								1
							},
							{
								LangCStr("states.HTTPID"),
								LangCStr("states.HTTPIDTT"),
								0
							},
				}, _copyStateNames, &_appConfig->_hoverTimer, false);

			ImGui::TableNextColumn();
			if (ImGui::Button(LangCStr("states.HTTPCopy")))
			{
				ImGui::SetClipboardText(state._webRequest.c_str());
			}
			ImGui::EndTable();
		}
	}ImGui::PopID();

	if (state._webRequest == "" || optionChanged)
	{
		std::stringstream ss;
		if (_copyStateNames && state._name != "")
			ss << "http://127.0.0.1:" << _appConfig->_httpPort << "/state?[\"" << state._name << "\"," << state._webRequestActive << "]";
		else
			ss << "http://127.0.0.1:" << _appConfig->_httpPort << "/state?[" << stateIdx << "," << state._webRequestActive << "]";
		state._webRequest = ss.str();
		//ImGui::SetClipboardText(state._webRequest.c_str());
	}

	ImGui::PushStyleColor(ImGuiCol_Separator, disabledCol);
	ImGui::Separator();
	ImGui::PopStyleColor();
}

void LayerManager::LayerInfo::CalculateLayerDepth()
{
	if (_pLayerMan == nullptr)
		return;

	_lastCalculatedParents.clear();

	_lastCalculatedParents.insert(_lastCalculatedParents.begin(), this);

	int depth = 0;
	std::string& searchMotionParent = _motionParent;
	LayerInfo* mp = _pLayerMan->GetLayer(searchMotionParent);
	while (mp != nullptr)
	{
		_lastCalculatedParents.insert(_lastCalculatedParents.begin(), mp);

		depth++;
		mp = _pLayerMan->GetLayer(mp->_motionParent);
	}

	_lastCalculatedDepth = depth;
}

bool LayerManager::LayerInfo::EvaluateLayerVisibility()
{
	if (!_visible)
		return false;

	bool visible = _visible;
	

	if (_hideWithParent)
	{
		CalculateLayerDepth();

		for (int mpIdx = _lastCalculatedParents.size()-1; mpIdx > -1; mpIdx--)
		{
			auto& mp = _lastCalculatedParents[mpIdx];
			bool mpVisible = mp->_visible;
			for (auto& t : mp->_tags)
			{
				mpVisible &= _pLayerMan->_tagList[t];
			}

			visible &= mpVisible;

			if (!visible)
				return false;

			if (!mp->_hideWithParent)
				break;

		}
	}

	if (_inFolder != "")
	{
		LayerInfo* folder = _pLayerMan->GetLayer(_inFolder);
		if (folder)
		{
			bool fVisible = folder->_visible;
			for (auto& t : folder->_tags)
			{
				fVisible &= _pLayerMan->_tagList[t];
			}
			visible &= fVisible;

		}
	}

	for (auto& t : _tags)
	{
		visible &= _pLayerMan->_tagList[t];
	}

	return visible;
}

void LayerManager::LayerInfo::DoIndividualMotion(bool talking, bool screaming, float talkAmount, double& rot, sf::Vector2<double>& motionScale, ImVec4& activeSpriteCol, sf::Vector2<double>& motionPos, bool becameVisible)
{
	float newMotionY = 0;
	float newMotionX = 0;

	int maxBounces = INT_MAX;

	switch (_bounceType)
	{
	case LayerManager::LayerInfo::BounceNone:
		break;
	case LayerManager::LayerInfo::BounceLoudness:
		_isBouncing = false;
		if (talking || screaming)
		{
			_isBouncing = true;

			newMotionX += _bounceMove.x * talkAmount;
			newMotionY += _bounceMove.y * talkAmount;
			rot += _bounceRotation * talkAmount;
			motionScale += sf::Vector2<double>(_bounceScale * talkAmount);
		}
		break;
	case LayerManager::LayerInfo::BounceOnce:
		maxBounces = 1;
	case LayerManager::LayerInfo::BounceRegular:
	{
		bool canStopBouncing = true;
		if ((talking || screaming) && _bounceFrequency > 0)
		{
			canStopBouncing = false;

			if (!_isBouncing)
			{
				_isBouncing = true;
				_bounceTimer.restart();
			}
		}

		if (_isBouncing)
		{
			float motionTime = _bounceTimer.getElapsedTime().asSeconds();
			auto bounceLayer = _pLayerMan->GetLayer(bounceTimerID);
			if (bounceLayer != nullptr)
			{
				motionTime = bounceLayer->_bounceTimer.getElapsedTime().asSeconds();
			}
			int bounces = floor(motionTime / _bounceFrequency);

			// if can stop bouncing but we're still finishing a bounce, keep going
			if (bounces == _prevNumBounces && canStopBouncing)
				canStopBouncing = false;

			_prevNumBounces = bounces;

			if (bounces < maxBounces)
			{
				motionTime -= bounces * _bounceFrequency;
				float phase = (motionTime / _bounceFrequency) * 2.0 * PI;

				float bounceAmount = (-0.5 * cos(phase) + 0.5);
				newMotionX += _bounceMove.x * bounceAmount;
				newMotionY += _bounceMove.y * bounceAmount;
				rot += _bounceRotation * bounceAmount;
				motionScale += sf::Vector2<double>(_bounceScale * bounceAmount);
			}
		}

		if (canStopBouncing)
		{
			_prevNumBounces = 0;
			_isBouncing = false;
		}

		break;
	}
	default:
		break;
	}

	if (_screamVibrate && _screamVibrateSpeed > 0)
	{
		bool canStopScreamVibrating = true;

		if (screaming )
		{
			canStopScreamVibrating = false;

			if (!_isScreamVibrating)
			{
				_isScreamVibrating = true;
				_screamVibrateTimer.restart();
			}
		}

		if (_isScreamVibrating)
		{
			float motionTime = _screamVibrateTimer.getElapsedTime().asSeconds();
			float cycleLength = 2.0 * PI * 0.05 / _screamVibrateSpeed;
			int cycles = floor(motionTime / cycleLength);

			// if can stop vibrating but we're still finishing a cycle, keep going
			if (cycles == _prevNumScreamVibrationCycles && canStopScreamVibrating)
				canStopScreamVibrating = false;
			_prevNumScreamVibrationCycles = cycles;
			motionPos.x += sin(motionTime / 0.05 * _screamVibrateSpeed) * _screamVibrateAmount;
			motionPos.y += sin(motionTime / 0.02 * _screamVibrateSpeed) * _screamVibrateAmount;
		}

		if (canStopScreamVibrating)
		{
			_prevNumScreamVibrationCycles = 0;
			_isScreamVibrating = false;
		}
	}
	

	if (_idleMotionEnabled)
	{
		bool talkActive = (talking && _swapWhenTalking || _isBouncing) && !_breatheWhileTalking;

		if (!talkActive && _breathFrequency > 0)
		{
			if (!_isBreathing)
			{
				_motionTimer.restart();
				_isBreathing = true;
			}
			float motionTime = _motionTimer.getElapsedTime().asSeconds();
			auto motionLayer = _pLayerMan->GetLayer(motionTimerID);
			if (motionLayer != nullptr)
			{
				motionTime = motionLayer->_motionTimer.getElapsedTime().asSeconds();
			}

			float coolDownTime = _breathFrequency / 5;

			bool coolingDown = motionTime < coolDownTime && !_breatheWhileTalking;
			float coolDownFactor = Clamp((coolDownTime - motionTime) / coolDownTime, 0.0, 1.0);

			motionTime = fmod(motionTime, _breathFrequency);
			float phase = (motionTime / _breathFrequency) * 2.0 * PI;
			if (coolingDown)
			{
				_breathAmount.x = std::max(_breathAmount.x * coolDownFactor, (-0.5f * (float)cos(phase) + 0.5f) * 1.0f - coolDownFactor);
				if (_breathCircular)
					_breathAmount.y = std::max(_breathAmount.y * coolDownFactor, (-0.5f * (float)sin(phase) + 0.5f) * 1.0f - coolDownFactor);
				else
					_breathAmount.y = std::max(_breathAmount.y * coolDownFactor, (-0.5f * (float)cos(phase) + 0.5f) * 1.0f - coolDownFactor);
			}
			else
			{
				_breathAmount.x = (-0.5f * cos(phase) + 0.5f);
				if (_breathCircular)
					_breathAmount.y = (-0.5f * sin(phase) + 0.5f);
				else
					_breathAmount.y = (-0.5f * cos(phase) + 0.5f);
			}
		}
		else
		{
			if (_isBreathing)
			{
				_motionTimer.restart();
				_isBreathing = false;
			}
			float motionTime = _motionTimer.getElapsedTime().asSeconds();
			auto motionLayer = _pLayerMan->GetLayer(motionTimerID);
			if (motionLayer != nullptr)
			{
				motionTime = motionLayer->_motionTimer.getElapsedTime().asSeconds();
			}

			float coolDownFactor = (_breathFrequency - motionTime) / _breathFrequency;

			_breathAmount.x = std::max(0.0f, _breathAmount.x * coolDownFactor);
			_breathAmount.y = std::max(0.0f, _breathAmount.y * coolDownFactor);
		}

		newMotionX += _breathAmount.x * _breathMove.x;
		newMotionY += _breathAmount.y * _breathMove.y;
		rot += _breathAmount.y * _breathRotation;

		if (_doBreathTint)
		{
			ImVec4 idleColAmount = activeSpriteCol * (1.0 - _breathAmount.y);
			ImVec4 breathColAmount = _breathTint * _breathAmount.y;
			activeSpriteCol = idleColAmount + breathColAmount;
		}

		motionScale = motionScale * sf::Vector2<double>(1.0, 1.0) + (double)_breathAmount.y * sf::Vector2<double>(_breathScale);
	}

	if (!becameVisible)
	{
		_motionY += (newMotionY - _motionY) * 0.3f;
		_motionX += (newMotionX - _motionX) * 0.3f;
	}
	else
	{
		_motionY = newMotionY;
		_motionX = newMotionX;
	}
	
	motionPos.x += _motionX;
	motionPos.y -= _motionY;
}

void LayerManager::LayerInfo::CalculateInheritedMotion(sf::Vector2<double>& motionScale, sf::Vector2<double>& motionPos, double& motionRot, double& motionParentRot, ImVec4& motionTint, sf::Vector2<double>& physicsPos, bool becameVisible, SpriteSheet* lastActiveSprite, float timeMult)
{
	LayerInfo* mp = _pLayerMan->GetLayer(_motionParent);

	//if (_name == "tail2 Copy")
		//__debugbreak();

	if (mp)
	{
		float motionDelayNow = _motionDelay;
		if (motionDelayNow < 0)
			motionDelayNow = 0;

		double directParentRot = 0;
		sf::Vector2f directParentScale = {1,1};

		sf::Transform mpTransform;

		if (motionDelayNow > 0)
		{

			sf::Time totalParentStoredTime;
			for (auto& frame : mp->_motionLinkData)
				totalParentStoredTime += frame._frameTime;

			if (motionDelayNow > totalParentStoredTime.asSeconds())
				motionDelayNow = totalParentStoredTime.asSeconds();

			size_t prev = 0;
			size_t next = 0;
			sf::Time cumulativeTime;
			sf::Time prevCumulativeTime;
			size_t idx = 0;
			for (auto& frame : mp->_motionLinkData)
			{
				if (cumulativeTime.asSeconds() > motionDelayNow)
				{
					next = idx;
					break;
				}

				if (cumulativeTime.asSeconds() <= motionDelayNow)
					prev = idx;

				prevCumulativeTime = cumulativeTime;
				cumulativeTime += frame._frameTime;
				idx++;
			}

			if (mp->_motionLinkData.size() > next)
			{
				float frameDuration = mp->_motionLinkData[next]._frameTime.asSeconds();
				float framePosition = motionDelayNow - prevCumulativeTime.asSeconds();
				double fraction = framePosition / frameDuration;
				motionScale = motionScale * (mp->_motionLinkData[prev]._scale + fraction * (mp->_motionLinkData[next]._scale - mp->_motionLinkData[prev]._scale));
				motionPos += mp->_motionLinkData[prev]._pos + fraction * (mp->_motionLinkData[next]._pos - mp->_motionLinkData[prev]._pos);
				motionRot += mp->_motionLinkData[prev]._rot + fraction * (mp->_motionLinkData[next]._rot - mp->_motionLinkData[prev]._rot);
				motionTint = mp->_motionLinkData[prev]._tint + (mp->_motionLinkData[next]._tint - mp->_motionLinkData[prev]._tint) * fraction;

				motionParentRot += mp->_motionLinkData[prev]._parentRot + fraction * (mp->_motionLinkData[next]._parentRot - mp->_motionLinkData[prev]._parentRot);
				//motionParentPos += mp->_motionLinkData[prev]._parentPos + fraction * (mp->_motionLinkData[next]._parentPos - mp->_motionLinkData[prev]._parentPos);

				mpTransform = mp->_motionLinkData[prev]._fullTransform;
			}
		}
		else if (mp->_motionLinkData.size() > 0)
		{
			directParentRot = mp->_motionLinkData[0]._rot;

			motionScale = motionScale * mp->_motionLinkData[0]._scale;
			motionPos += mp->_motionLinkData[0]._pos;
			motionRot += directParentRot;
			motionTint = mp->_motionLinkData[0]._tint;

			motionParentRot += mp->_motionLinkData[0]._parentRot;
			//motionParentPos += mp->_motionLinkData[0]._parentPos;

			mpTransform = mp->_motionLinkData[0]._fullTransform;
		}

		sf::Transform originMove;
		sf::Vector2f originalOffset = _pos - mp->_pos;

		originMove.translate(-originalOffset);

		float offsetRot = motionRot + motionParentRot;

		if (motionParentRot == 0)
		{
			//rotate the offset around the parent's origin to line it up with parent rotation
			// (this is already done for layers with "Rotate Children" enabled)
			offsetRot = motionRot + mp->_rot;
			originalOffset = Rotate(originalOffset, Deg2Rad(-mp->_rot));
		}

		sf::Vector2f offsetScaled = originalOffset * sf::Vector2f(motionScale);
		sf::Vector2f offsetRotated = Rotate(offsetScaled, Deg2Rad(offsetRot));

		originMove.translate(offsetRotated);

    motionPos = sfVector2d(originMove.transformPoint(sf::Vector2f(motionPos)));

		bool physics = (_motionDrag > 0 || _motionSpring > 0);
		physicsPos = motionPos;

		if (physics && becameVisible)
		{
			_lastAccel = { 0.f, 0.f };
			_physicsTimer.restart();
		}
		else if (physics && lastActiveSprite != nullptr && _motionLinkData.size() > 0)
		{
			double motionDrag = _motionDrag;
			double motionSpring = _motionSpring;
			double fadeIn = _physicsTimer.getElapsedTime().asSeconds() / 0.5;
			if (fadeIn < 1.0)
			{
				motionDrag = _motionDrag * fadeIn;
				motionSpring = _motionSpring * fadeIn;
			}

			const MotionLinkData& lastFrame = _motionLinkData.front();
			sf::Vector2<double> oldScale(lastFrame._scale.x, lastFrame._scale.y);
			sf::Vector2<double> oldPos(lastFrame._physicsPos.x, lastFrame._physicsPos.y);

			sf::Vector2<double> idealAccel = (sf::Vector2<double>(motionPos) - oldPos);
			sf::Vector2<double> accel = sf::Vector2<double>(_lastAccel) + (idealAccel - sf::Vector2<double>(_lastAccel)) * (1.0f - motionSpring);
			sf::Vector2<double> newPhysicsPos = oldPos + (1.0 - motionDrag) * accel * timeMult;
			_lastAccel = accel;

			sf::Vector2<double> offset = sf::Vector2<double>(motionPos) - newPhysicsPos;
			double movementDist = Length(offset);

			sf::Vector2<double> rotOffset = offset;
			if (!_pLayerMan->_appConfig->_undoRotationEffectFix)
				rotOffset.x *= -1;

			float totalRot = _rot + motionRot + motionParentRot;

			auto physicsPivot = _pivot;
			if (_preCropPivot.x > -99999)
			{
				physicsPivot = _preCropPivot;
			}

			sf::Vector2<double> pivotDiff = sf::Vector2<double>(physicsPivot) - sf::Vector2<double>(.5f, .5f);
			if (_physicsIgnorePivots)
			{
				pivotDiff = sf::Vector2<double>(-_weightDirection);
			}
			pivotDiff = Rotate(pivotDiff, Deg2Rad(totalRot));

			float lenPivot = Length(pivotDiff);

			if (lenPivot > 0 && movementDist > 0 && _rotationEffect != 0)
			{
				float rotMult = Dot(rotOffset, pivotDiff);// / (movementDist * lenPivot);
				motionRot += _rotationEffect * rotMult;// *(movementDist * lenPivot);
			}

			if (_sprites[SP_IDLE].sprite && movementDist > 0)
			{
				totalRot = _rot + motionRot + motionParentRot;

				//use pivot direction only as a means of deciding the squash direction, not for weighting/strength
				sf::Vector2<double>pivotDirLocal = (sf::Vector2<double>(.5f, .5f) - sf::Vector2<double>(physicsPivot));
				if (_physicsIgnorePivots)
					pivotDirLocal = sf::Vector2<double>(_weightDirection);

				pivotDirLocal.x = pivotDirLocal.x == 0.0 ? 0.0 : 1.0 - 2.0 * (int)(pivotDirLocal.x < 0);
				pivotDirLocal.y = pivotDirLocal.y == 0.0 ? 0.0 : 1.0 - 2.0 * (int)(pivotDirLocal.y < 0);

				sf::Vector2<double> pivotStrength = sf::Vector2<double>(_motionStretchStrength.x * (pivotDirLocal.x == 0 ? 1 : pivotDirLocal.x), _motionStretchStrength.y * (pivotDirLocal.y == 0 ? 1 : pivotDirLocal.y));
				double pivotLen = Length(pivotDirLocal);
				sf::Vector2<double> pivotDir = pivotDirLocal / (pivotLen == 0 ? 1 : pivotLen);
				float angle = pivotLen == 0 ? 0 : atan2(pivotDir.y, pivotDir.x);

				// make the offset symmetrical if the corresponding pivot axis is 0
				if (pivotDirLocal.x == 0)
					offset.x = -Abs(offset.x);

				if (pivotDirLocal.y == 0)
					offset.y = -Abs(offset.y);

				//rotate all to match the sprite
				sf::Vector2<double> rotatedOffset = Rotate(offset, Deg2Rad(-totalRot));
				sf::Vector2<double> rotatedOffsetDir = rotatedOffset / movementDist;

				sf::Vector2<double> stretchFactor = pivotStrength * (movementDist / EllipseRadius(angle, _sprites[SP_IDLE]->Size()));

				float xStretch = -rotatedOffsetDir.x * stretchFactor.x;
				float yStretch = -rotatedOffsetDir.y * stretchFactor.y;
				switch (_motionStretch)
				{
				case MS_PreserveVolume:
				{
					motionScale = motionScale * Clamp(sf::Vector2<double>(1.0 + xStretch - yStretch, 1.0 + yStretch - xStretch), sf::Vector2<double>(_stretchScaleMin), sf::Vector2<double>(_stretchScaleMax));
					break;
				}
				case MS_Linear:
					motionScale = motionScale * Clamp(sf::Vector2<double>(1.0 + xStretch, 1.0 + yStretch), sf::Vector2<double>(_stretchScaleMin), sf::Vector2<double>(_stretchScaleMax));
					break;
					//case MS_Circular:
					//	break;
				case MS_None:
				default:
					break;
				}
			}

			physicsPos = newPhysicsPos;

			if (_distanceLimit == 0.f)
			{
				newPhysicsPos = motionPos;
			}
			else if (_distanceLimit > 0.f && movementDist >= _distanceLimit)
			{
				sf::Vector2<double> offsetDir = offset / movementDist;
				newPhysicsPos = motionPos - offsetDir * _distanceLimit;
			}

			motionPos = newPhysicsPos;
		}
	}
}

void LayerManager::LayerInfo::DoConstantMotion(sf::Time& frameTime, sf::Vector2<double>& mpScale, sf::Vector2<double>& mpPos, double& mpRot)
{
	_storedConstantRot += _constantRot * frameTime.asSeconds();

	mpRot += _storedConstantRot;
}

void LayerManager::LayerInfo::CalculateDraw(float windowHeight, float windowWidth, float talkLevel, float talkMax, PhonemeMask phMask)
{
	sf::Time frameTime = _frameTimer.restart();
	float fps = 1.0 / frameTime.asSeconds();

	float timeMult = 1.0;
	if (fps > 60)
	{
		timeMult = 60.0 / fps;
	}

	SpriteSheet* lastActiveSprite = _activeSprite;

	_activeSprite = nullptr;

	if (!_sprites[SP_IDLE].sprite)
		return;

	for (auto& sp : _sprites)
		sp.second->_visible = false;

	_sprites[SP_IDLE]->_visible = true;

	_activeSprite = _sprites[SP_IDLE].get();

	ImVec4 activeSpriteCol = _sprites[SP_IDLE].tint;

	bool reallyVisible = EvaluateLayerVisibility();
	bool becameVisible = (reallyVisible == true) && (_oldVisible == false);

	float talkFactor = 0;
	if (talkMax > 0)
	{
		talkFactor = talkLevel / talkMax;
		talkFactor = pow(talkFactor, 0.5);

		if (becameVisible)
		{
			_talkRunningAverage = talkFactor;
		}
		else if (_smoothTalkFactor && _smoothTalkFactorSize > 0)
		{
			_talkRunningAverage -= _talkRunningAverage / _smoothTalkFactorSize;
			_talkRunningAverage += talkFactor / _smoothTalkFactorSize;

			talkFactor = _talkRunningAverage;
		}

		_lastTalkFactor = talkFactor;
	}

	float talkAmount = Clamp(std::fmax(0.f, (talkFactor - _talkThreshold) / (1.0f - _talkThreshold)), 0.0, 1.0);

	if (becameVisible && _restartAnimsOnVisible)
	{
		for (auto& sp : _sprites)
			if (sp.second)
				sp.second->Restart();

		_motionTimer.restart();
	}
	
	_oldVisible = reallyVisible;

	bool screaming = _scream && talkFactor > _screamThreshold;

	if (_isScreaming && _screamTimer.getElapsedTime().asSeconds() < _minScreamTime)
		screaming = true;

	bool talking = !screaming && talkFactor > _talkThreshold;
	DetermineVisibleSprites(talking, screaming, activeSpriteCol, talkAmount, phMask);

	_wasTalking = talking;

	sf::Vector2<double>  motionScale = { 1.0,1.0 };
	sf::Vector2<double>  motionPos = { 0, 0 };
	sf::Vector2<double>  physicsPos = motionPos;
	double motionRot = 0;
	double motionParentRot = 0;
	ImVec4 mpTint;

	sf::Vector2<double> centerToPivot(_pivot - sf::Vector2<double>(0.5, 0.5));
	sf::Vector2<double> idleCenterToPivotPX(centerToPivot * sf::Vector2<double>(_sprites[SP_IDLE]->Size()));
	sf::Vector2<double> activeSpriteCenter(0.5 * sf::Vector2<double>(_activeSprite->Size()) + sf::Vector2<double>(_activeSprite->_offsetFromIdle));
	sf::Vector2<double> pivot(activeSpriteCenter + idleCenterToPivotPX);

	bool hasParent = !(_motionParent == "" || _motionParent == "-1");
	bool parentInDifferentFolder = false;
	if (hasParent)
	{
		parentInDifferentFolder = true;
		std::string currentParentID = _motionParent;
		auto currentParent = _pLayerMan->GetLayer(currentParentID);
		//walk up the tree and make sure NO ancestor is in the same folder as this
		while (currentParent)
		{
			if (currentParent->_inFolder == _inFolder)
			{
				parentInDifferentFolder = false;
				break;
			}
			currentParentID = currentParent->_motionParent;
			currentParent = _pLayerMan->GetLayer(currentParentID);
		}
	}

	if (_inFolder != "" && (!hasParent || parentInDifferentFolder))
	{
		LayerInfo* folder = _pLayerMan->GetLayer(_inFolder);
		motionScale = sf::Vector2<double>(folder->_scale);
		motionPos = sf::Vector2<double>(folder->_pos);
		motionRot = folder->_rot;
	}

	if (hasParent)
		CalculateInheritedMotion(motionScale, motionPos, motionRot, motionParentRot, mpTint, physicsPos, becameVisible, lastActiveSprite, timeMult);

	if (_inheritTint)
		activeSpriteCol = mpTint;

	if (!hasParent || _allowIndividualMotion)
		DoIndividualMotion(talking, screaming, talkAmount, motionRot, motionScale, activeSpriteCol, motionPos, becameVisible);

	DoConstantMotion(frameTime, motionScale, motionPos, motionRot);

	AddTrackingMovement(motionPos, motionRot, motionScale);

	if (screaming)
	{
		if (!_isScreaming)
		{
			_screamTimer.restart();
			_isScreaming = true;
		}
	}
	else
	{
		_isScreaming = false;
	}

	MotionLinkData thisFrame;
	thisFrame._frameTime = frameTime;
	thisFrame._pos = motionPos;
	thisFrame._physicsPos = physicsPos;
	thisFrame._scale = motionScale;
	thisFrame._rot = motionRot;
	thisFrame._parentRot = motionParentRot + (_passRotationToChildLayers ? _rot : 0.0);
	thisFrame._tint = activeSpriteCol;

	thisFrame._fullTransform.scale(sf::Vector2f(motionScale)).rotate((float)motionRot).translate(sf::Vector2f(motionPos));

	_motionLinkData.push_front(thisFrame);

	sf::Time totalMotionStoredTime;
	for (auto& frame : _motionLinkData)
		totalMotionStoredTime += frame._frameTime;

	while (totalMotionStoredTime > (sf::seconds(1.1)+frameTime) && _motionLinkData.size() > 0)
	{
		totalMotionStoredTime -= _motionLinkData.back()._frameTime;
		_motionLinkData.pop_back();
	}

	motionRot += _rot + motionParentRot;
	motionPos += sf::Vector2<double>(_pos);
	motionScale = sf::Vector2<double>(_scale) * motionScale;

	_activeSprite->setOrigin(sf::Vector2f(pivot));
	_activeSprite->setScale(sf::Vector2f(motionScale));
	_activeSprite->setPosition(sf::Vector2f( windowWidth / 2 + motionPos.x, windowHeight / 2 + motionPos.y ));
	_activeSprite->setRotation(motionRot);
	_activeSprite->SetColor(activeSpriteCol);

}

void LayerManager::LayerInfo::PostDraw()
{
	if (_pendingBlinkRestart)
	{
		_blinkTimer.restart();
		_pendingBlinkRestart = false;
	}
}

void LayerManager::LayerInfo::DetermineVisibleSprites(bool talking, bool screaming, ImVec4& activeSpriteCol, float& talkAmount, PhonemeMask phMask)
{
	SpriteType activeType = SP_IDLE;

	bool blinkAvailable = _sprites[SP_BLINK]->HasTexture() && !talking && !screaming;
	bool talkBlinkAvailable = _blinkWhileTalking && _sprites[SP_TALKBLINK]->HasTexture() && talking && !screaming;

	bool canStartBlinking = (talkBlinkAvailable || blinkAvailable) && !_isBlinking && _useBlinkFrame;

	bool shouldBlink = canStartBlinking && _blinkTimer.getElapsedTime().asSeconds() > _blinkDelay + _blinkVarDelay;
	float blinkDur = _blinkDuration;

	auto blinkSync = _pLayerMan->GetLayer(blinkSyncID);
	if (blinkSync != nullptr)
	{
		shouldBlink = canStartBlinking && (/*blinkSync->_isBlinking ||*/ blinkSync->_blinkTimer.getElapsedTime().asSeconds() > blinkSync->_blinkDelay + blinkSync->_blinkVarDelay);
		blinkDur = blinkSync->_blinkDuration;
		//if (!blinkSync->_isBlinking)
		//	_isBlinking = false;
	}

	if (shouldBlink)
	{
		_isBlinking = true;
		_pendingBlinkRestart = true;
		if (!_sprites[SP_BLINK]->IsSynced())
			_sprites[SP_BLINK]->Restart();
		if (!_sprites[SP_TALKBLINK]->IsSynced())
			_sprites[SP_TALKBLINK]->Restart();
	}

	if (_isBlinking)
	{
		if (talkBlinkAvailable)
		{
			activeType = SP_TALKBLINK;
			_sprites[activeType]->SetColor(_sprites[activeType].tint);
			activeSpriteCol = _sprites[activeType].tint;
		}
		else if (blinkAvailable)
		{
			activeType = SP_BLINK;
			_sprites[activeType]->SetColor(_sprites[activeType].tint);
			activeSpriteCol = _sprites[activeType].tint;
		}


		if (!_pendingBlinkRestart && _blinkTimer.getElapsedTime().asSeconds() > blinkDur)
		{
			_isBlinking = false;
			_blinkVarDelay = GetRandom11() * _blinkVariation;
		}
	}

	if ((_sprites[SP_TALK]->HasTexture() || _usePhonemes) && _swapWhenTalking && talking)
	{
		activeType = SP_TALK;
		
		if (_usePhonemes)
		{
			switch (phMask)
			{
			case PH_NONE:
				break;
			case PH_A:
				activeType = SP_PH_A;
				break;
			case PH_E:
				activeType = SP_PH_E;
				break;
			case PH_S:
				activeType = SP_PH_S;
				break;
			case PH_P:
				activeType = SP_PH_P;
				break;
			case PH_W:
				activeType = SP_PH_W;
				break;
			default:
				break;
			}
		}

		if(_separatePhonemeTints)
			activeSpriteCol = _sprites[activeType].tint;
		else
			activeSpriteCol = _sprites[SP_TALK].tint;

		_sprites[activeType]->SetColor(activeSpriteCol);

		if (_smoothTalkTint)
		{
			if (_separatePhonemeTints)
				activeSpriteCol = _sprites[activeType].tint * talkAmount + _sprites[SP_IDLE].tint * (1.0 - talkAmount);
			else
				activeSpriteCol = _sprites[SP_TALK].tint * talkAmount + _sprites[SP_IDLE].tint * (1.0 - talkAmount);
		}

		if (!_wasTalking && _restartTalkAnim)
		{
			_sprites[activeType]->Restart();
		}
	}
	else if (_sprites[SP_SCREAM]->HasTexture() && screaming)
	{
		activeType = SP_SCREAM;

		if (_usePhonemes)
		{
			switch (phMask)
			{
			case PH_NONE:
				break;
			case PH_A:
				activeType = SP_SC_PH_A;
				break;
			case PH_E:
				activeType = SP_SC_PH_E;
				break;
			case PH_S:
				activeType = SP_SC_PH_S;
				break;
			case PH_P:
				activeType = SP_SC_PH_P;
				break;
			case PH_W:
				activeType = SP_SC_PH_W;
				break;
			default:
				break;
			}
		}

		if (_separatePhonemeTints)
			activeSpriteCol = _sprites[activeType].tint;
		else
			activeSpriteCol = _sprites[SP_SCREAM].tint;

		_sprites[activeType]->SetColor(activeSpriteCol);
	}

	for (auto& sp : _sprites)
		sp.second->_visible = false;

	_activeSprite = _sprites[activeType].get();
	_sprites[activeType]->_visible = true;
}

void LayerManager::LayerInfo::AddTrackingMovement(sf::Vector2<double>& mpPos, double& mpRot, sf::Vector2<double>& mpScale)
{
	bool doTracking = _trackingEnabled && (_trackingType != TRACKING_NONE);
	if (!doTracking)
		return;

	if (_useGlobalTracking)
		_trackingSettings = _pLayerMan->_globalTracking.get();
	else
		_trackingSettings = _uniqueTracking.get();

	if (_useGlobalTrackingMotion)
		_trackingMotion = _pLayerMan->_globalTrackingMotion.get();
	else
		_trackingMotion = _uniqueTrackingMotion.get();

	sf::Vector2f newTrackingAmount = {0, 0};

	float mouseEffect = 1.f;
	float axisEffect = 1.f;
	if (_trackingType == TRACKING_BOTH)
	{
		mouseEffect = _mouseEffect;
		axisEffect = _joypadEffect;
	}

	bool visible = EvaluateLayerVisibility();
	if (visible || !_trackingMotion->_trackingOffWhenHidden)
	{
		if ((_trackingType & TRACKING_MOUSE) && _pLayerMan->_appConfig->_mouseTrackingEnabled)
		{
			sf::Vector2f mousePos = (sf::Vector2f)GamePad::getMousePosition();//(sf::Vector2f)sf::Mouse::getPosition();

			auto neutralPos = _trackingSettings->_mouseNeutralPos;
			if (_trackingSettings->_mouseNeutralFollowsWindow)
				neutralPos += sf::Vector2f(_pLayerMan->_appConfig->_window.getPosition());

			if (Length(mousePos-neutralPos) < 2)//mousePos == neutralPos)
			{
				printf("mouse centered");
			}

			//if (_pLayerMan->_appConfig->_mouseRelative)
			//	mousePos += neutralPos;

			sf::Vector2f mouseMove = (mousePos - neutralPos);

			const sf::Vector2f mouseMult = Clamp(mouseMove / _trackingSettings->_mouseAreaSize, -1.f, 1.f);

			newTrackingAmount += mouseMult*mouseEffect;
		}

		if ((_trackingType & TRACKING_CONTROLLER) && _pLayerMan->_appConfig->_controllerTrackingEnabled)
		{
			auto& gamePads = GamePad::getGamePads();

			if(_trackingSettings->_trackingJoystick.first != -1 && !sf::Joystick::isConnected(_trackingSettings->_trackingJoystick.first))
				gamePads = GamePad::enumerateGamePads();

			if (_trackingSettings->_trackingJoystick.first == -1)
			{
				if (_trackingSettings->_trackingSelect == TRACKINGSELECT_FIRST)
				{
					// select the first connected joystick
					for (int jStick = 0; jStick < sf::Joystick::Count; jStick++)
					{
						if (sf::Joystick::isConnected(jStick))
						{
							_trackingSettings->_trackingJoystick = { jStick, gamePads[jStick]};
							break;
						}
					}
				}
				else if (_trackingSettings->_trackingSelect == TRACKINGSELECT_SPECIFIC)
				{
					for (int jStick = 0; jStick < sf::Joystick::Count; jStick++)
					{
						GamePadID ident = gamePads[jStick];
						if (sf::Joystick::isConnected(jStick) && ident == _trackingSettings->_trackingJoystick.second)
						{
							_trackingSettings->_trackingJoystick = { jStick, ident };
							break;
						}
					}
				}
				
			}

			if (_trackingSettings->_trackingJoystick.first != -1 && sf::Joystick::isConnected(_trackingSettings->_trackingJoystick.first))
			{
				int joypadID = _trackingSettings->_trackingJoystick.first;

				if (_trackingSettings->_trackingJoystick.second.empty())
				{
					_trackingSettings->_trackingJoystick.second = gamePads[joypadID];
				}

				sf::Vector2f axisPos;
				switch (_trackingSettings->_trackingAxis)
				{
				case AXIS_XY:
					axisPos.x = 0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::X);
					axisPos.y = 0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::Y);
					break;
				case AXIS_UV:
					axisPos.x = 0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::U);
					axisPos.y = 0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::V);
					break;
				case AXIS_POV:
					axisPos.x = 0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::PovX);
					axisPos.y = -0.01f * GamePad::getAxisPosition(joypadID, sf::Joystick::Axis::PovY);
					break;
				}

				const sf::Vector2f deadspot(_trackingSettings->_axisDeadzone, _trackingSettings->_axisDeadzone);
				const sf::Vector2f signAxis(axisPos.x >= 0 ? 1.f : -1.f, axisPos.y >= 0 ? 1.f : -1.f);
				float axisLength = Length(axisPos);
				const sf::Vector2f axisDir = axisLength > 0 ? axisPos / axisLength : sf::Vector2f(0.f, 0.f);

				float deadCompensationX = (1.f - _trackingSettings->_axisDeadzone * Abs(axisDir.x));
				float deadCompensationY = (1.f - _trackingSettings->_axisDeadzone * Abs(axisDir.y));

				sf::Vector2f axisAmount;
				axisAmount.x = (Clamp(Abs(axisPos.x) - _trackingSettings->_axisDeadzone * Abs(axisDir.x), 0.f, 1.f) / deadCompensationX) * signAxis.x;
				axisAmount.y = (Clamp(Abs(axisPos.y) - _trackingSettings->_axisDeadzone * Abs(axisDir.y), 0.f, 1.f) / deadCompensationY) * signAxis.y;

				// map active range to stick
				float rangeX = _trackingSettings->_axisRangeH.y - _trackingSettings->_axisRangeH.x;
				float rangeY = _trackingSettings->_axisRangeV.y - _trackingSettings->_axisRangeV.x;

				double slopeX = 0;
				double slopeY = 0;

				//                 output range / input range
				//               1 - (-1) = 2
				if (rangeX != 0.0) slopeX = 2.f / rangeX;
				if (rangeY != 0.0) slopeY = 2.f / rangeY;

				//     output = output_start + slope * (input - input_start)
				float mappedX = Clamp(-1.f + slopeX * (axisAmount.x - _trackingSettings->_axisRangeH.x), -1.f, 1.f);
				float mappedY = Clamp(-1.f + slopeY * (axisAmount.y - _trackingSettings->_axisRangeV.x), -1.f, 1.f);

				sf::Vector2f mappedAxis(mappedX, mappedY);

				newTrackingAmount = Clamp(newTrackingAmount + mappedAxis * axisEffect, -1.f, 1.f);
			}
		}
		
	}

	float smooth = 1 + _trackingMotion->_trackingSmooth * 10;
	_trackingAmount -= _trackingAmount / smooth;
	_trackingAmount += newTrackingAmount / smooth;

	if (_trackingMotion->_followElliptical)
	{
		// limit the vector length to 1
		float moveLength = Length(_trackingAmount);
		if(moveLength > 1.0)
			_trackingAmount = _trackingAmount / moveLength;
	}

	sf::Vector2<double> newTrackingPos = sf::Vector2<double>(_trackingAmount) * sf::Vector2<double>(_trackingMotion->_trackingMoveLimits);
	sf::Vector2<double> newTrackingRot = sf::Vector2<double>(_trackingAmount) * sf::Vector2<double>(_trackingMotion->_trackingRotation);

	auto trackingAmountScale = _trackingAmount;

	if (_trackingMotion->_trackingScaleMode >= TRACKINGSCALE_SIMPLE_BOTTOMLEFT)
	{
		// remap track amount to range 0,1 from -1,1

		trackingAmountScale = (_trackingAmount + sf::Vector2f(1.f, 1.f)) * 0.5f;
		trackingAmountScale.y = 1.0 - trackingAmountScale.y;
	}
	else
	{
		trackingAmountScale.y *= -1;

		if (_trackingMotion->_trackingScaleAbsolute == 1)
			trackingAmountScale = Abs(trackingAmountScale);
	}

	sf::Vector2<double> newTrackingScaleY = sf::Vector2<double>(trackingAmountScale.y, trackingAmountScale.y) * sf::Vector2<double>(_trackingMotion->_trackingScaleVertical);
	sf::Vector2<double> newTrackingScaleX = sf::Vector2<double>(trackingAmountScale.x, trackingAmountScale.x) * sf::Vector2<double>(_trackingMotion->_trackingScaleHorizontal);

	sf::Vector2<double> newTrackingScale = newTrackingScaleX + newTrackingScaleY;
	if(_trackingMotion->_clampTrackingScale)
		newTrackingScale = Clamp(newTrackingScale, sf::Vector2<double>(_trackingMotion->_trackingScaleClamp.x, _trackingMotion->_trackingScaleClamp.x), sf::Vector2<double>(_trackingMotion->_trackingScaleClamp.y, _trackingMotion->_trackingScaleClamp.y));

	mpPos += newTrackingPos;
	mpRot = mpRot + newTrackingRot.x + newTrackingRot.y;
	mpScale = mpScale + newTrackingScale;
}

bool LayerManager::LayerInfo::DrawGUI(ImGuiStyle& style, int layerID)
{
	float uiScale = _pLayerMan->_appConfig->scalingFactor;

	float UIUnit = ImGui::GetFrameHeight();

	ImVec4 col = style.Colors[ImGuiCol_Text];
	sf::Color btnColor = toSFColor(col);

	bool allowContinue = true;

	std::vector<int> toRemove;
	for (int l = 0; l < _folderContents.size(); l++)
	{
		auto* layer = _pLayerMan->GetLayer(_folderContents[l]);
		if (layer != nullptr)
		{
			layer->_lastHeaderPos = { -1,-1 };
			layer->_lastHeaderScreenPos = { -1,-1 };
			layer->_lastHeaderSize = { 0,0 };
		}
		else
			toRemove.insert(toRemove.begin(), l);
	}
	for (int rem : toRemove)
	{
		_folderContents.erase(_folderContents.begin() + rem);
	}


	ImGui::PushID((_id).c_str()); {

#ifdef DEBUG
		std::string name = "[" + std::to_string(layerID) + "] " + _name;
#else
		std::string name = _name;
#endif
		if (_isFolder)
			name = "[" + _name + "]";

		name += "##0";

		sf::Vector2f headerBtnSize(UIUnit - 2, UIUnit - 2);
		ImVec2 headerButtonsPos = { ImGui::GetWindowWidth() - UIUnit * 7, ImGui::GetCursorPosY() };

		float indentSize = 8 * uiScale;

		_lastHeaderScreenPos = toSFVector(ImGui::GetCursorScreenPos());
		_lastHeaderPos = toSFVector(ImGui::GetCursorPos());
		_lastHeaderSize = sf::Vector2f(ImGui::GetContentRegionAvail().x - 8 * uiScale, ImGui::GetFrameHeight());

		if (_isFolder)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
			ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
		}

		if (_scrollToHere)
		{
			ImGui::SetNextItemOpen(true);
		}

		if (_layerColor.w != 0)
			ImGui::PushStyleColor(ImGuiCol_Header, _layerColor);
		ImGui::SetNextItemStorageID(ImGui::GetID(_id.c_str()));

		float nameEnd = ImGui::CalcTextSize(name.c_str()).x + UIUnit;

		if (ImGui::CollapsingHeader(ANSIToUTF8(name).c_str(), ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_AllowOverlap))
		{
			if (_scrollToHere)
			{
				_scrollToHere = false;
				if (!_isFolder)
					ImGui::SetScrollHereY();
			}

			if (_layerColor.w != 0)
				ImGui::PopStyleColor();

			ImGui::Indent(indentSize);

			if (_isFolder)
			{
				ImGui::PopStyleVar(2);
				ImGui::PopStyleColor();

				bool anyFiltered = false;
				for (auto& filter : _pLayerMan->_tagFilters)
					anyFiltered |= filter.second;

				DrawTransformsGUI(indentSize, style);
				ImGui::Separator();

				for (int l = 0; l < _folderContents.size(); l++)
				{
					int layerIdx = 0;
					auto* layer = _pLayerMan->GetLayer(_folderContents[l], &layerIdx);
					if (layer != nullptr)
					{
						bool filtered = false;
						if (anyFiltered)
						{
							filtered = true;
							for (auto& t : layer->_tags)
								if (_pLayerMan->_tagFilters[t] == true)
									filtered = false;
						}

						if (filtered)
							continue;

						layer->DrawGUI(style, layerIdx);
					}
						
				}
			}
			else
			{
				_pLayerMan->_hoveredLayers.push_back(_id);

				float imgBtnWidth = UIUnit * 6 - 2;
				float smlImageBtnWidth = UIUnit * 3.5 - 2;
				float animBtnWidth = UIUnit;
				float checkboxPos;

				if (ImGui::BeginTable("imagebuttons", 3, ImGuiTableFlags_SizingFixedSame))
				{
					ImGui::TableNextColumn();

					ImGui::AlignTextToFramePadding();
					SpriteSelectGUI(SP_IDLE, imgBtnWidth, animBtnWidth, btnColor, uiScale);

					checkboxPos = ImGui::GetCursorPosY();

					ImGui::TableNextColumn();

					if (_swapWhenTalking)
					{
						ImGui::AlignTextToFramePadding();
						SpriteSelectGUI(SP_TALK, imgBtnWidth, animBtnWidth, btnColor, uiScale);
					}

					ImGui::TableNextColumn();

					if (_useBlinkFrame)
					{
						float blinkBtnSize = _blinkWhileTalking ? smlImageBtnWidth : imgBtnWidth;

						ImGui::AlignTextToFramePadding();
						ImGui::Text(LangCStr(g_spriteNames[SP_BLINK]));
						SpriteSelectGUI(SP_BLINK, blinkBtnSize, animBtnWidth, btnColor, uiScale, true);

						if (_blinkWhileTalking)
						{
							SpriteSelectGUI(SP_TALKBLINK, blinkBtnSize, animBtnWidth, btnColor, uiScale, true);
							checkboxPos = ImGui::GetCursorPosY() - ImGui::GetFrameHeightWithSpacing();
						}
					}

					ImGui::EndTable();
				}

				ImGui::SetCursorPosY(checkboxPos);
				ImGui::Checkbox(LangCStr("layer.RestartVis"), &_restartAnimsOnVisible);
				ToolTip(LangCStr("layer.RestartVisTT"), &_pLayerMan->_appConfig->_hoverTimer);

				if (LesserCollapsingHeader(LangCStr("comp.Compositing")))
				{
					BetterIndent(indentSize, _id + "comp");
					{
						bool scaleFilterChanged = SwapButtons(LangCStr("comp.ScaleFilter"), {
							{
								LangCStr("comp.Linear"),
								LangCStr("comp.LinearTT"),
								1
							},
							{
								LangCStr("comp.Nearest"),
								LangCStr("comp.NearestTT"),
								0
							},
							}, _scaleFiltering, &_pLayerMan->_appConfig->_hoverTimer);
						if (scaleFilterChanged)
						{
							for (auto& sp : _sprites)
							{
								if(sp.second)
									sp.second->setSmooth(_scaleFiltering);
							}
						}

						AddResetButton("alphaCutoff", _alphaClip, 0.0f, _pLayerMan->_appConfig, &style);
						FloatSliderDrag(LangCStr("comp.Cutoff", true), &_alphaClip, 0.0, 1.0, "%.3f", ImGuiSliderFlags_ClampOnInput, _pLayerMan->_uiConfig->_numberEditType);
						ToolTip(LangCStr("comp.CutoffTT"), &_pLayerMan->_appConfig->_hoverTimer);

						sf::BlendMode oldBlendMode = _blendMode;
						std::string bmName = "";
						for (auto& bm : g_blendmodes)
							if (bm.second == oldBlendMode)
								bmName = LangCStr(bm.first);
						if (ImGui::BeginCombo(LangCStr("comp.BlendMode", true), bmName.c_str()))
						{
							for (auto& bm : g_blendmodes)
							{
								if (ImGui::Selectable(LangCStr(bm.first), bm.second == oldBlendMode))
								{
									_blendMode = bm.second;
								}
							}
							ImGui::EndCombo();
						}
						ToolTip(LangCStr("comp.BlendModeTT"), &_pLayerMan->_appConfig->_hoverTimer);

						LayerInfo* oldClip = _pLayerMan->GetLayer(_clipID);
						std::string clipName = oldClip ? oldClip->_name : LangCStr("common.Off");
						if (_clipToMultiple)
						{
							clipName = _clipIDs.size() > 0 ? LangCStr("common.Multiple") : LangCStr("common.Off");
						}

						const char* comboID = LangCStr("comp.ClipLayer");
						std::string& selectID = _clipID;
						std::function<bool(const LayerManager::LayerInfo&)> comboFilter = [&](const LayerManager::LayerInfo& fLayer) {
							if (fLayer._id != _id && fLayer._clipID != _id)// && fLayer._isFolder == false)
								return true;

							return false;
							};

						LayerSelectCombo(comboID, clipName, selectID, comboFilter, _clipToMultiple ? &_clipIDs : nullptr);

						ToolTip(LangCStr("comp.ClipLayerTT"), &_pLayerMan->_appConfig->_hoverTimer);

						if (ImGui::Checkbox(LangCStr("comp.ClipInvert"), &_isClipInverted))
						{
							std::cout << "Invert Clip: " << _isClipInverted << std::endl;
						}
						ToolTip(LangCStr("comp.ClipInvertTT"), &_pLayerMan->_appConfig->_hoverTimer);

						ImGui::SameLine();

						if (ImGui::Checkbox(LangCStr("comp.ClipMulti"), &_clipToMultiple))
						{
							if (_clipToMultiple && _clipIDs.size() == 0 && oldClip != nullptr)
								_clipIDs.push_back(_clipID);
						}
						ToolTip(LangCStr("comp.ClipMultiTT"), &_pLayerMan->_appConfig->_hoverTimer);


					}
					BetterUnindent(_id + "comp");
				}


				////////////////////////////////// TALKING /////////////////////////////////////////////////////////////////////////////////////
				ImGui::Separator();

				AddResetButton("talkThresh", _talkThreshold, 0.15f, _pLayerMan->_appConfig, &style, true);
				ImVec2 barPos = ImGui::GetCursorScreenPos();
				ImGui::SliderFloat(LangCStr("layer.TalkThreshold"), &_talkThreshold, 0.0, 1.0, "%.3f");
				barPos.x += style.GrabMinSize * 0.5;
				barPos.y += ImGui::GetItemRectSize().y;
				float barWidth = ImGui::CalcItemWidth() - (style.GrabMinSize + UIUnit + style.ItemSpacing.x*2);
				ToolTip(LangCStr("layer.TalkThresholdTT"), &_pLayerMan->_appConfig->_hoverTimer);
				ImGui::NewLine();

				DrawThresholdBar(_lastTalkFactor, _talkThreshold, barPos, uiScale, barWidth);

				ImGui::Checkbox(LangCStr("layer.TalkSprite"), &_swapWhenTalking);
				ToolTip(LangCStr("layer.TalkSpriteTT"), &_pLayerMan->_appConfig->_hoverTimer);

				if (ImGui::BeginTable("smoothinputtable", 2, ImGuiTableFlags_SizingFixedFit))
				{
					ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
					ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
					ImGui::TableNextColumn();
					ImGui::Checkbox(LangCStr("layer.SmoothInput"), &_smoothTalkFactor);
					ToolTip(LangCStr("layer.SmoothInputTT"), &_pLayerMan->_appConfig->_hoverTimer);

					ImGui::TableNextColumn();
					if (_smoothTalkFactor)
					{
						FloatSliderDrag("##Amount", &_smoothTalkFactorSize, 0.0, 50.0, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
						ToolTip(LangCStr("layer.SmoothInputTT2"), &_pLayerMan->_appConfig->_hoverTimer, true);
					}
					ImGui::EndTable();
				}

				if (LesserCollapsingHeader(LangCStr("layer.MoreTalkSettings")))
				{
					BetterIndent(indentSize, _id + "talk");

					ImGui::Checkbox(LangCStr("layer.RestartTalkAnim"), &_restartTalkAnim);
					ToolTip(LangCStr("layer.RestartTalkAnimTT"), &_pLayerMan->_appConfig->_hoverTimer);

					ImGui::Checkbox(LangCStr("layer.SmoothTint"), &_smoothTalkTint);
					ToolTip(LangCStr("layer.SmoothTintTT"), &_pLayerMan->_appConfig->_hoverTimer);

					ImGui::Checkbox(LangCStr("layer.PhonemeDetect"), &_usePhonemes);
					ToolTip(LangCStr("layer.PhonemeDetectTT"), &_pLayerMan->_appConfig->_hoverTimer);

					ImGui::SameLine();
					ImGui::Checkbox(LangCStr("layer.SeparateTint"), &_separatePhonemeTints);
					ToolTip(LangCStr("layer.SeparateTintTT"), &_pLayerMan->_appConfig->_hoverTimer);

					if (_usePhonemes)
					{
						if(ImGui::BeginTable((_id + "ph_tab_1").c_str(), 5, ImGuiTableFlags_SizingStretchProp))
						{
							ImGui::TableSetupColumn("##padL", ImGuiTableColumnFlags_WidthStretch);
							ImGui::TableSetupColumn("##1", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##2", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##3", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##padR", ImGuiTableColumnFlags_WidthStretch);

							ImGui::TableNextColumn();
							ImGui::TableNextColumn();
							// A vowel
							SpriteSelectGUI(SP_PH_A, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// E vowel
							SpriteSelectGUI(SP_PH_E, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// S sibilance
							SpriteSelectGUI(SP_PH_S, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::EndTable();
						}

						if(ImGui::BeginTable((_id + "ph_tab_2").c_str(), 4, ImGuiTableFlags_SizingStretchProp))
						{
							ImGui::TableSetupColumn("##padL", ImGuiTableColumnFlags_WidthStretch);
							ImGui::TableSetupColumn("##1", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##2", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##padR", ImGuiTableColumnFlags_WidthStretch);

							ImGui::TableNextColumn();
							ImGui::TableNextColumn();
							// P/B plosive
							SpriteSelectGUI(SP_PH_P, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// P/B plosive
							SpriteSelectGUI(SP_PH_W, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::EndTable();
						}
					}

					BetterUnindent(_id + "talk");
				}


				//////////////////////////////////////// SCREAMING /////////////////////////////////////////////////////////////////////////////

				ImVec2 subHeaderBtnPos = { ImGui::GetWindowWidth() - headerBtnSize.x * 8, ImGui::GetCursorPosY() };
				if (ImGui::CollapsingHeader(LangCStr("layer.Screaming"), ImGuiTreeNodeFlags_AllowOverlap))
				{
					ToolTip(LangCStr("layer.ScreamingTT"), &_pLayerMan->_appConfig->_hoverTimer);
					BetterIndent(indentSize, "screaming" + _id);

					ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });

					SpriteSelectGUI(SP_SCREAM, imgBtnWidth, animBtnWidth, btnColor, uiScale);

					if (_usePhonemes)
					{
						if (ImGui::BeginTable((_id + "phsc_tab_1").c_str(), 5, ImGuiTableFlags_SizingStretchProp))
						{
							ImGui::TableSetupColumn("##padL", ImGuiTableColumnFlags_WidthStretch);
							ImGui::TableSetupColumn("##1", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##2", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##3", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##padR", ImGuiTableColumnFlags_WidthStretch);

							ImGui::TableNextColumn();
							ImGui::TableNextColumn();
							// A vowel
							SpriteSelectGUI(SP_SC_PH_A, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// E vowel
							SpriteSelectGUI(SP_SC_PH_E, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// S sibilance
							SpriteSelectGUI(SP_SC_PH_S, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::EndTable();
						}

						if (ImGui::BeginTable((_id + "phsc_tab_2").c_str(), 4, ImGuiTableFlags_SizingStretchProp))
						{
							ImGui::TableSetupColumn("##padL", ImGuiTableColumnFlags_WidthStretch);
							ImGui::TableSetupColumn("##1", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##2", ImGuiTableColumnFlags_WidthFixed, UIUnit * 6);
							ImGui::TableSetupColumn("##padR", ImGuiTableColumnFlags_WidthStretch);

							ImGui::TableNextColumn();
							ImGui::TableNextColumn();
							// P/B plosive
							SpriteSelectGUI(SP_SC_PH_P, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::TableNextColumn();
							// P/B plosive
							SpriteSelectGUI(SP_SC_PH_W, smlImageBtnWidth, animBtnWidth, btnColor, uiScale, false, !_separatePhonemeTints);

							ImGui::EndTable();
						}
					}

					AddResetButton("screamThresh", _screamThreshold, 0.15f, _pLayerMan->_appConfig, &style, true, &barPos);
					ImVec2 barPos = ImGui::GetCursorScreenPos();

					ImGui::SliderFloat(LangCStr("layer.ScreamThreshold"), &_screamThreshold, 0.0, 1.0, "%.3f");
					barPos.x += style.GrabMinSize * 0.5;
					barPos.y += ImGui::GetItemRectSize().y;
					float barWidth = ImGui::CalcItemWidth() - (style.GrabMinSize + UIUnit + style.ItemSpacing.x * 2);
					ToolTip(LangCStr("layer.ScreamThresholdTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
					ImGui::NewLine();

					DrawThresholdBar(_lastTalkFactor, _screamThreshold, barPos, uiScale, barWidth);

					AddResetButton("minscream", _minScreamTime, 0.2f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.MinScreamTime", true), &_minScreamTime, 0.0, 5.0, "%.1f s", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.MinScreamTimeTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

					ImGui::Checkbox(LangCStr("layer.Vibrate"), &_screamVibrate);
					ToolTip(LangCStr("layer.VibrateTT"), &_pLayerMan->_appConfig->_hoverTimer);
					AddResetButton("vibamt", _screamVibrateAmount, 5.f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.VibrateAmt", true), &_screamVibrateAmount, 0.0, 50.0, "%.1f px", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.VibrateAmtTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
					AddResetButton("vibspeed", _screamVibrateSpeed, 1.f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.VibrateSpd", true), &_screamVibrateSpeed, 0.0, 5.0, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.VibrateSpdTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

					ImGui::PopStyleVar();

					BetterUnindent("screaming" + _id);
				}
				else
					ToolTip(LangCStr("layer.ScreamingTT"), &_pLayerMan->_appConfig->_hoverTimer);

				auto oldCursorPos = ImGui::GetCursorPos();
				ImGui::SetCursorPos(subHeaderBtnPos);
				ImGui::Checkbox("##Scream", &_scream);
				ImGui::SetCursorPos(oldCursorPos);

				/////////////////////////////////////////////////// BLINKING ////////////////////////////////////////////////////////////////////////////////////////

				subHeaderBtnPos = { ImGui::GetWindowWidth() - headerBtnSize.x * 8, ImGui::GetCursorPosY() };
				if (ImGui::CollapsingHeader(LangCStr("layer.Blinking"), ImGuiTreeNodeFlags_AllowOverlap))
				{
					ToolTip(LangCStr("layer.BlinkingTT"), &_pLayerMan->_appConfig->_hoverTimer);
					BetterIndent(indentSize, "blinking" + _id);

					ImGui::Checkbox(LangCStr("layer.BlinkTalk"), &_blinkWhileTalking);
					ToolTip(LangCStr("layer.BlinkTalkTT"), &_pLayerMan->_appConfig->_hoverTimer);

					ImGui::BeginDisabled(blinkSyncID != "");

					AddResetButton("blinkdur", _blinkDuration, 0.2f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.BlinkDur", true), &_blinkDuration, 0.0, 10.0, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.BlinkDurTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
					AddResetButton("blinkdelay", _blinkDelay, 6.f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.BlinkDelay", true), &_blinkDelay, 0.0, 10.0, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.BlinkDelayTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
					AddResetButton("blinkvar", _blinkVariation, 4.f, _pLayerMan->_appConfig, &style);
					FloatSliderDrag(LangCStr("layer.BlinkVar", true), &_blinkVariation, 0.0, 5.0, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType);
					ToolTip(LangCStr("layer.BlinkVarTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

					ImGui::EndDisabled();
					
					BetterUnindent("blinking" + _id);

					LayerInfo* oldSync = _pLayerMan->GetLayer(blinkSyncID);
					std::string syncName = oldSync ? oldSync->_name : "Off";
					std::function<bool(const LayerManager::LayerInfo&)> syncComboFilter = [&](const LayerManager::LayerInfo& fLayer) {
						return (fLayer._id != _id && fLayer.blinkSyncID != _id && fLayer._isFolder == false);
						};

					ImGui::PushID("blinksync");
					LayerSelectCombo(LangCStr("layer.SyncToLayer", true), syncName, blinkSyncID, syncComboFilter);
					ToolTip(LangCStr("layer.BlinkSyncTT"), &_pLayerMan->_appConfig->_hoverTimer);
					ImGui::PopID();

				}
				else
					ToolTip(LangCStr("layer.BlinkingTT"), &_pLayerMan->_appConfig->_hoverTimer);

				oldCursorPos = ImGui::GetCursorPos();
				ImGui::SetCursorPos(subHeaderBtnPos);
				ImGui::Checkbox("##Blink", &_useBlinkFrame);
				ImGui::SetCursorPos(oldCursorPos);

				bool hasParent = !(_motionParent == "" || _motionParent == "-1");

				if (!hasParent)
					ImGui::SetNextItemOpen(false);

				////////////////////////////////////////////////// MOTION INHERIT /////////////////////////////////////////////////////////////////////////

				subHeaderBtnPos = { ImGui::GetWindowWidth() - headerBtnSize.x * 8, ImGui::GetCursorPosY() };
				if (ImGui::CollapsingHeader(LangCStr("layer.MotionInherit"), ImGuiTreeNodeFlags_AllowOverlap) && hasParent)
				{
					ToolTip(LangCStr("layer.MotionInheritTT"), &_pLayerMan->_appConfig->_hoverTimer);
					BetterIndent(indentSize, "motioninherit" + _id);

					if (hasParent)
					{
						if (LesserButton(LangCStr("layer.ViewGraph")))
						{
							//ImGui::OpenPopup("Inheritance Graph##motionInheritanceGraphPopup");
							_inheritanceGraphOpen = true;
							_inheritanceGraphWasOpen = false;
							_inheritanceGraphStartPos = ImGui::GetCursorScreenPos();
						}

						float md = _motionDelay;
						AddResetButton("motionDelay", _motionDelay, 0.f, _pLayerMan->_appConfig, &style);
						if (FloatSliderDrag(LangCStr("layer.Desync", true), &md, 0.0, 1.0, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType))
							_motionDelay = Clamp(md, 0.0, 1.0);

						ToolTip(LangCStr("layer.DesyncTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

						AddResetButton("motionDrag", _motionDrag, 0.f, _pLayerMan->_appConfig, &style);
						if (FloatSliderDrag(LangCStr("layer.Drag", true), &_motionDrag, 0.f, .999f, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
							_motionDrag = Clamp(_motionDrag, 0.f, .999f);
						ToolTip(LangCStr("layer.DragTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

						AddResetButton("motionSpring", _motionSpring, 0.f, _pLayerMan->_appConfig, &style);
						if (FloatSliderDrag(LangCStr("layer.Spring", true), &_motionSpring, 0.f, .999f, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
							_motionSpring = Clamp(_motionSpring, 0.f, .999f);
						ToolTip(LangCStr("layer.SpringTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

						AddResetButton("motionDistLimit", _distanceLimit, -1.f, _pLayerMan->_appConfig, &style);
						FloatSliderDrag(LangCStr("layer.DistLimit", true), &_distanceLimit, 0.0, 100.f, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
						ToolTip(LangCStr("layer.DistLimitTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

						AddResetButton("rotationEffect", _rotationEffect, 0.f, _pLayerMan->_appConfig, &style);
						FloatSliderDrag(LangCStr("layer.RotEffect", true), &_rotationEffect, -5.f, 5.f, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType);
						ToolTip(LangCStr("layer.RotEffectTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

						AddResetButton("stretchReset", _motionStretch, MS_None, _pLayerMan->_appConfig, &style);
						std::vector<const char*> stretchNames;
						for (auto& name : g_motionStretchNames)
							stretchNames.push_back(LangCStr(name));
						ImGui::Combo(LangCStr("layer.Stretch", true), (int*)&_motionStretch, stretchNames.data(), MotionStretch_End);
						ToolTip(LangCStr("layer.StretchTT"), &_pLayerMan->_appConfig->_hoverTimer);

						if (_motionStretch != MS_None)
						{
							AddResetButton("stretchStrengthReset", _motionStretchStrength, sf::Vector2f(1.0f, 1.0f), _pLayerMan->_appConfig, &style);
							Float2SliderDrag(LangCStr("layer.StretchStr", true), &_motionStretchStrength.x, -2.0f, 2.0f, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
							ToolTip(LangCStr("layer.StretchStrTT"), &_pLayerMan->_appConfig->_hoverTimer);

							AddResetButton("minStretchReset", _stretchScaleMin, sf::Vector2f(0.5f, 0.5f), _pLayerMan->_appConfig, &style);
							Float2SliderDrag(LangCStr("layer.StretchMin", true), &_stretchScaleMin.x, -2.0f, 2.0f, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
							ToolTip(LangCStr("layer.StretchMinTT"), &_pLayerMan->_appConfig->_hoverTimer);

							AddResetButton("maxStretchReset", _stretchScaleMax, sf::Vector2f(2.0f, 2.0f), _pLayerMan->_appConfig, &style);
							Float2SliderDrag(LangCStr("layer.StretchMax", true), &_stretchScaleMax.x, -2.0f, 2.0f, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
							ToolTip(LangCStr("layer.StretchMaxTT"), &_pLayerMan->_appConfig->_hoverTimer);
						}

						ImGui::Checkbox(LangCStr("layer.IgnorePivots"), &_physicsIgnorePivots);
						ToolTip(LangCStr("layer.IgnorePivotsTT"), &_pLayerMan->_appConfig->_hoverTimer);

						if (_preCropPivot.x > -99999)
						{
							if (LesserButton(LangCStr("layer.ClearCropPivot")))
							{
								_clearingPreCropPivot = true;
							}
							ToolTip(LangCStr("layer.ClearCropPivotTT"), &_pLayerMan->_appConfig->_hoverTimer);
						}
						bool confirmClearPivot = 0;
						ConfirmModal(LangCStr("layer.ClearCropPivot"), &confirmClearPivot, _clearingPreCropPivot);
						if (confirmClearPivot)
						{
							_preCropPivot = { -99999, 0 };
							_clearingPreCropPivot = false;
						}

						if (_physicsIgnorePivots)
						{
							float spacing = style.ItemSpacing.x;
							float spacingY = style.ItemSpacing.y;
							ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0,0 });

							if (ImGui::RadioButton("##topleft", _weightDirection == sf::Vector2f(-1.0, -1.0))) { _weightDirection = { -1.0, -1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##top", _weightDirection == sf::Vector2f(0.0, -1.0))) { _weightDirection = { 0.0, -1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##topRight", _weightDirection == sf::Vector2f(1.0, -1.0))) { _weightDirection = { 1.0, -1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);

							if (ImGui::RadioButton("##left", _weightDirection == sf::Vector2f(-1.0, 0.0))) { _weightDirection = { -1.0, 0.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##middle", _weightDirection == sf::Vector2f(0.0, 0.0))) { _weightDirection = { 0.0, 0.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##right", _weightDirection == sf::Vector2f(1.0, 0.0))) { _weightDirection = { 1.0, 0.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine(0, spacing * 2);
							ImGui::Text("Weight Direction");

							ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0,spacingY * 2 });

							if (ImGui::RadioButton("##bottomleft", _weightDirection == sf::Vector2f(-1.0, 1.0))) { _weightDirection = { -1.0, 1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##bottom", _weightDirection == sf::Vector2f(0.0, 1.0))) { _weightDirection = { 0.0, 1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);
							ImGui::SameLine();
							if (ImGui::RadioButton("##bottomright", _weightDirection == sf::Vector2f(1.0, 1.0))) { _weightDirection = { 1.0, 1.0 }; }
							ToolTip(LangCStr("layer.WeightSelectTT"), &_pLayerMan->_appConfig->_hoverTimer);

							ImGui::PopStyleVar(2);
						}
						

						ImGui::Checkbox(LangCStr("layer.HideWithParent"), &_hideWithParent);
						ToolTip(LangCStr("layer.HideWithParentTT"), &_pLayerMan->_appConfig->_hoverTimer);

						ImGui::Checkbox(LangCStr("layer.InheritTint"), &_inheritTint);
						ToolTip(LangCStr("layer.InheritTintTT"), &_pLayerMan->_appConfig->_hoverTimer);

						ImGui::Checkbox(LangCStr("layer.AllowIndivMotion"), &_allowIndividualMotion);
						ToolTip(LangCStr("layer.AllowIndivMotionTT"), &_pLayerMan->_appConfig->_hoverTimer);

					}

					BetterUnindent("motioninherit" + _id);
				}
				else
					ToolTip(LangCStr("layer.MotionInheritTT"), &_pLayerMan->_appConfig->_hoverTimer);


				oldCursorPos = ImGui::GetCursorPos();
				ImGui::SetCursorPos(subHeaderBtnPos);
				LayerInfo* oldMp = _pLayerMan->GetLayer(_motionParent);
				std::string mpName = oldMp ? oldMp->_name : LangCStr("common.Off");
				ImGui::SetNextItemWidth(headerBtnSize.x * 7);
				std::function<bool(const LayerManager::LayerInfo&)> mpComboFilter = [&](const LayerManager::LayerInfo& fLayer) {
					if (fLayer._id != _id && fLayer._motionParent != _id && fLayer._isFolder == false)
						return true;

					return false;
					};

				LayerSelectCombo("##MotionInherit", mpName, _motionParent, mpComboFilter);

				ImGui::SetCursorPos(oldCursorPos);

				/////////////////////////////////////////////////// INDIVIDUAL MOTION ////////////////////////////////////////////////////////////////////////

				bool indivEnabled = !hasParent || _allowIndividualMotion;

				ImVec2 headerSize = {};
				ImVec2 headerPosition = {};

				ImGui::BeginDisabled(!indivEnabled);
				{
					subHeaderBtnPos = { ImGui::GetWindowWidth() - headerBtnSize.x * 8, ImGui::GetCursorPosY() };

					if (!indivEnabled)
						ImGui::SetNextItemOpen(false);

					if (ImGui::CollapsingHeader(LangCStr("layer.IndivMotion"), ImGuiTreeNodeFlags_AllowOverlap))
					{
						ToolTip(LangCStr("layer.IndivMotionTT"), &_pLayerMan->_appConfig->_hoverTimer);

						BetterIndent(indentSize, "indivMotion" + _id);

						if (ImGui::BeginTabBar("##indivMotionTabs"))
						{
							if (ImGui::BeginTabItem(LangCStr("layer.Talking")))
							{
								std::vector<const char*> bobOptions = { "common.None", "motion.Loudness", "motion.Regular", "motion.Once" };
								if (ImGui::BeginCombo(LangCStr("layer.MotionType", true), LangCStr(bobOptions[_bounceType])))
								{
									if (ImGui::Selectable(LangCStr("common.None", true), _bounceType == BounceNone))
										_bounceType = BounceNone;
									ToolTip(LangCStr("motion.NoneTT"), &_pLayerMan->_appConfig->_hoverTimer);
									if (ImGui::Selectable(LangCStr("motion.Loudness", true), _bounceType == BounceLoudness))
										_bounceType = BounceLoudness;
									ToolTip(LangCStr("motion.LoudnessTT"), &_pLayerMan->_appConfig->_hoverTimer);
									if (ImGui::Selectable(LangCStr("motion.Regular", true), _bounceType == BounceRegular))
										_bounceType = BounceRegular;
									ToolTip(LangCStr("motion.RegularTT"), &_pLayerMan->_appConfig->_hoverTimer);
									if (ImGui::Selectable(LangCStr("motion.Once", true), _bounceType == BounceOnce))
										_bounceType = BounceOnce;
									ToolTip(LangCStr("motion.OnceTT"), &_pLayerMan->_appConfig->_hoverTimer);
									ImGui::EndCombo();
								}
								ToolTip(LangCStr("layer.MotionTypeTT"), &_pLayerMan->_appConfig->_hoverTimer);

								if (_bounceType != BounceNone)
								{
									ImGui::PushID("talkingMotion");
									AddResetButton("bounceMoveReset", _bounceMove, sf::Vector2f( 0.0, 0.0 ), _pLayerMan->_appConfig, &style);
									float data[2] = { _bounceMove.x, _bounceMove.y };
									if (Float2SliderDrag(LangCStr("transform.Move", true), data, -100, 100, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
										_bounceMove = { data[0], data[1] };
									ToolTip(LangCStr("layer.MoveTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									AddResetButton("bouncerotatereset", _bounceRotation, 0.0f, _pLayerMan->_appConfig, &style);
									FloatSliderDrag(LangCStr("transform.Rot", true), &_bounceRotation, -180.f, 180.f, "%.1f deg", 0, _pLayerMan->_uiConfig->_numberEditType);
									ToolTip(LangCStr("layer.RotTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									AddResetButton("breathscale", _bounceScale, sf::Vector2f(0.0, 0.0), _pLayerMan->_appConfig, &style);
									float data2[2] = { _bounceScale.x, _bounceScale.y };
									if (Float2SliderDrag(LangCStr("transform.Scale", true), data2, -1, 1, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
									{
										if (!_bounceScaleConstrain)
										{
											_bounceScale.x = data2[0];
											_bounceScale.y = data2[1];
										}
										else if (data2[0] != _bounceScale.x)
										{
											_bounceScale = { data2[0] , data2[0] };
										}
										else if (data2[1] != _bounceScale.y)
										{
											_bounceScale = { data2[1] , data2[1] };
										}
									}
									ToolTip(LangCStr("layer.ScaleTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									ImGui::PushID("BounceScaleConstrain"); {
										ImGui::Checkbox(LangCStr("transform.Constrain"), &_bounceScaleConstrain);
										ToolTip(LangCStr("transform.ConstrainTT"), &_pLayerMan->_appConfig->_hoverTimer);
									}ImGui::PopID(); //bouncescaleconstrain


									if (_bounceType == BounceRegular || _bounceType == BounceOnce)
									{
										AddResetButton("bobtime", _bounceFrequency, 0.333f, _pLayerMan->_appConfig, &style);
										FloatSliderDrag(LangCStr("layer.CycleTime", true), &_bounceFrequency, 0.0, 2.0, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType);
										ToolTip(LangCStr("layer.CycleTimeTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
									}

									ImGui::PopID();
								}

								LayerInfo* oldSync = _pLayerMan->GetLayer(bounceTimerID);
								std::string syncName = oldSync ? oldSync->_name : LangCStr("common.Off");

								std::function<bool(const LayerManager::LayerInfo&)> syncComboFilter = [&](const LayerManager::LayerInfo& fLayer) {
									return (fLayer._id != _id && fLayer.bounceTimerID != _id && fLayer._isFolder == false);
									};

								ImGui::PushID("TalkSync");
								LayerSelectCombo(LangCStr("layer.SyncToLayer", true), syncName, bounceTimerID, syncComboFilter);
								ToolTip(LangCStr("layer.TalkSyncTT"), &_pLayerMan->_appConfig->_hoverTimer);
								ImGui::PopID();

								ImGui::EndTabItem();
							}
							ToolTip(LangCStr("layer.TalkingTT"), &_pLayerMan->_appConfig->_hoverTimer);

							if (ImGui::BeginTabItem(LangCStr("layer.Idle")))
							{
								ImGui::PushID("IdleMotion");

								ImGui::Checkbox(LangCStr("layer.IdleEnable"), &_idleMotionEnabled);
								if (_idleMotionEnabled)
								{
									AddResetButton("breathmove", _breathMove, sf::Vector2f(0.0, 0.0), _pLayerMan->_appConfig, &style);
									float data[2] = { _breathMove.x, _breathMove.y };
									if (Float2SliderDrag(LangCStr("transform.Move", true), data, -100, 100, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
										_breathMove = { data[0], data[1] };
									ToolTip(LangCStr("layer.MoveTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									AddResetButton("breathrotate", _breathRotation, 0.0f, _pLayerMan->_appConfig, &style);
									FloatSliderDrag(LangCStr("transform.Rot", true), &_breathRotation, -180.f, 180.f, "%.1f deg", 0, _pLayerMan->_uiConfig->_numberEditType);
									ToolTip(LangCStr("layer.RotTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									AddResetButton("breathscale", _breathScale, sf::Vector2f(0.0, 0.0), _pLayerMan->_appConfig, &style);
									float data2[2] = { _breathScale.x, _breathScale.y };
									if (Float2SliderDrag(LangCStr("transform.Scale", true), data2, -1, 1, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
									{
										if (!_breathScaleConstrain)
										{
											_breathScale.x = data2[0];
											_breathScale.y = data2[1];
										}
										else if (data2[0] != _breathScale.x)
										{
											_breathScale = { data2[0] , data2[0] };
										}
										else if (data2[1] != _breathScale.y)
										{
											_breathScale = { data2[1] , data2[1] };
										}
									}
									ToolTip(LangCStr("layer.ScaleTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									ImGui::PushID("BreathScaleConstrain"); {
										ImGui::Checkbox(LangCStr("transform.Constrain"), &_breathScaleConstrain);
										ToolTip(LangCStr("transform.ConstrainTT"), &_pLayerMan->_appConfig->_hoverTimer);
									}ImGui::PopID(); //breathscaleconstrain

									ImGui::Checkbox(LangCStr("layer.IdleCircular"), &_breathCircular);
									ToolTip(LangCStr("layer.IdleCircularTT"), &_pLayerMan->_appConfig->_hoverTimer);

									ImGui::Checkbox(LangCStr("layer.IdleWhilstTalking"), &_breatheWhileTalking);
									ToolTip(LangCStr("layer.IdleWhilstTalkingTT"), &_pLayerMan->_appConfig->_hoverTimer);

									AddResetButton("breathfreq", _breathFrequency, 4.f, _pLayerMan->_appConfig, &style);
									FloatSliderDrag(LangCStr("layer.CycleTime", true), &_breathFrequency, 0.0, 10.f, "%.2f s", 0, _pLayerMan->_uiConfig->_numberEditType);
									ToolTip(LangCStr("layer.CycleTimeTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

									ImGui::Checkbox(LangCStr("layer.IdleColor"), &_doBreathTint);
									ToolTip(LangCStr("layer.IdleColorTT"), &_pLayerMan->_appConfig->_hoverTimer);

									if (_doBreathTint)
									{
										AddResetButton("breathtintreset", _breathTint, _sprites[SP_IDLE].tint, _pLayerMan->_appConfig, &style);
										ImGui::ColorEdit4(LangCStr("layer.IdleColorTint"), &_breathTint.x, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_NoInputs);
									}

								}

								LayerInfo* oldSync = _pLayerMan->GetLayer(motionTimerID);
								std::string syncName = oldSync ? oldSync->_name : LangCStr("common.Off");
								std::function<bool(const LayerManager::LayerInfo&)> syncComboFilter = [&](const LayerManager::LayerInfo& fLayer) {
									return (fLayer._id != _id && fLayer.motionTimerID != _id && fLayer._isFolder == false);
									};

								LayerSelectCombo(LangCStr("layer.SyncToLayer", true), syncName, motionTimerID, syncComboFilter);
								ToolTip(LangCStr("layer.IdleSyncTT"), &_pLayerMan->_appConfig->_hoverTimer);
								
								ImGui::PopID(); //IdleMotion

								ImGui::EndTabItem();
							}

							if (ImGui::BeginTabItem(LangCStr("layer.Constant")))
							{
								if (ImGui::Button(LangCStr("layer.ConstantReset")))
								{
									_storedConstantScale = { 1.f, 1.f };
									_storedConstantPos = { 0,0 };
									_storedConstantRot = 0;
								}
								ToolTip(LangCStr("layer.ConstantResetTT"), &_pLayerMan->_appConfig->_hoverTimer);

								AddResetButton("rotspeedreset", _constantRot, 0.0, _pLayerMan->_appConfig, &style);
								float cRot = _constantRot;
								if (FloatSliderDrag(LangCStr("layer.ConstantRot", true), &cRot, -360, 360, "%.1f deg/s", 0, _pLayerMan->_uiConfig->_numberEditType))
									_constantRot = cRot;
								ToolTip(LangCStr("layer.ConstantRotTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
								ImGui::EndTabItem();
							}

							ImGui::EndTabBar();
						}
						BetterUnindent("indivMotion" + _id);
					}
					else if (indivEnabled)
					{
						ToolTip(LangCStr("layer.IndivMotionTT"), &_pLayerMan->_appConfig->_hoverTimer);

					}
					headerSize = ImGui::GetItemRectSize();
					headerPosition = ImGui::GetItemRectMin();

					auto oldCursorPos = ImGui::GetCursorPos();
					ImGui::SetCursorPos(subHeaderBtnPos);

					if (_bounceType != BounceNone)
					{
						if (GreaterButton("T##TalkEnableHeader", { UIUnit, UIUnit }, false))
						{
							_lastEnabledBounceType = _bounceType;
							_bounceType = BounceNone;
						}
					}
					else
					{
						if (LesserButton("T##TalkEnableHeader", { UIUnit, UIUnit }, false))
						{
							_bounceType = _lastEnabledBounceType;
						}
					}
					ToolTip(LangCStr("layer.TalkingToggle"), &_pLayerMan->_appConfig->_hoverTimer);
					ImGui::SameLine();
					if (_idleMotionEnabled)
					{
						if (GreaterButton("I##IdleEnableHeader", { UIUnit, UIUnit }, false))
							_idleMotionEnabled = false;
					}
					else
					{
						if (LesserButton("I##IdleEnableHeader", { UIUnit, UIUnit }, false))
							_idleMotionEnabled = true;
					}
					ToolTip(LangCStr("layer.IdleToggle"), &_pLayerMan->_appConfig->_hoverTimer);


					ImGui::SetCursorPos(oldCursorPos);
				}
				ImGui::EndDisabled();
				if (hasParent)
				{
					auto curpos = ImGui::GetCursorPos();

					if (!indivEnabled)
					{
						headerSize.x -= UIUnit * 1.5;
						ImGui::SetCursorScreenPos(headerPosition);
						ImGui::InvisibleButton("indivMotionDisabledTooltip", headerSize);
						ToolTip(LangCStr("layer.IndivDisabledTT"), &_pLayerMan->_appConfig->_hoverTimer);
					}

					subHeaderBtnPos.x = ImGui::GetContentRegionMax().x - UIUnit;
					ImGui::SetCursorPos(subHeaderBtnPos);
					ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0,0 });
					ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });
					if (ImGui::ImageButton("allowIndivMotion", _allowIndividualMotion ? *_lockOpenIcon : *_lockClosedIcon, headerBtnSize, sf::Color::Transparent, btnColor))
					{
						_allowIndividualMotion = !_allowIndividualMotion;
					}
					ImGui::PopStyleVar(2);
					if (_allowIndividualMotion)
						ToolTip(LangCStr("layer.IndivToggleTT1"), &_pLayerMan->_appConfig->_hoverTimer);
					else
						ToolTip(LangCStr("layer.IndivToggleTT2"), &_pLayerMan->_appConfig->_hoverTimer);


					ImGui::SetCursorPos(curpos);
				}

				///////////////////////////////////////////////// TRACKING ///////////////////////////////////////////////

				if (_useGlobalTracking)
					_trackingSettings = _pLayerMan->_globalTracking.get();
				else
					_trackingSettings = _uniqueTracking.get();

				if (_useGlobalTrackingMotion)
					_trackingMotion = _pLayerMan->_globalTrackingMotion.get();
				else
					_trackingMotion = _uniqueTrackingMotion.get();

				subHeaderBtnPos = { ImGui::GetWindowWidth() - headerBtnSize.x * 8, ImGui::GetCursorPosY() };
				_pLayerMan->DrawTrackingGUI(_trackingSettings, _trackingMotion, indentSize, _trackingType, _useGlobalTracking, _useGlobalTrackingMotion, style, this, false);
				oldCursorPos = ImGui::GetCursorPos();
				ImGui::SetCursorPos(subHeaderBtnPos);
				ImGui::Checkbox("##trackingEnabled", &_trackingEnabled);
				ToolTip(LangCStr("track.TrackingTT"), &_pLayerMan->_appConfig->_hoverTimer);
				ImGui::SetCursorPos(oldCursorPos);

				DrawTransformsGUI(indentSize, style);
				ImGui::Separator();

			}

			ImGui::Unindent(indentSize);

		}
		else
		{
			if (ImGui::IsItemHovered() && _isFolder == false)
				_pLayerMan->_hoveredLayers.push_back(_id);

			if (_layerColor.w != 0)
				ImGui::PopStyleColor();

			if (_isFolder)
			{
				ImGui::PopStyleVar(2);
				ImGui::PopStyleColor();
			}
		}

		auto oldCursorPos = ImGui::GetCursorPos();
		
		if (_tags.size() > 0)
		{
			std::string extra = "";
			if (_tags.size() > 1)
				extra = " + " + std::to_string(_tags.size() - 1);

			auto tagCol = style.Colors[ImGuiCol_ButtonActive] * 0.7 + style.Colors[ImGuiCol_Text] * 0.3;

			ImGui::SetCursorPos(ImVec2(nameEnd, headerButtonsPos.y + style.FramePadding.y));
			ImGui::Image(*_pLayerMan->_textureMan->GetIcon(TextureManager::ICON_TAG), {UIUnit*0.7f, UIUnit*0.7f}, toSFColor(tagCol));
			ImGui::SetCursorPos(ImVec2(nameEnd + UIUnit, headerButtonsPos.y + style.FramePadding.y));
			ImGui::TextColored(tagCol, (*_tags.begin() + extra).c_str());
		}

		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0,0 });
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });


		if (_pLayerMan->_appConfig->_unloadTimeoutEnabled && !_isFolder)
		{
			auto pinPos = headerButtonsPos;
			pinPos.x -= UIUnit;
			ImGui::SetCursorPos(pinPos);
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
			if (ImGui::ImageButton("pinloaded", _pinLoaded ? *_pinIcon : *_pinOffIcon, headerBtnSize, sf::Color::Transparent, btnColor))
			{
				_pinLoaded = !_pinLoaded;

				SetUnloadingTimer(_pLayerMan->_appConfig->_unloadTimeout);
			}
			ImGui::PopStyleColor();
			ToolTip(_pinLoaded ? LangCStr("layer.Pinned") : LangCStr("layer.Unpinned"), _pinLoaded ? LangCStr("layer.UnPinTT") : LangCStr("layer.PinTT"), & _pLayerMan->_appConfig->_hoverTimer);
		}
		
		ImGui::SetCursorPos(headerButtonsPos);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0.5));
		sf::Color visBtnColor = btnColor;
		if (_pLayerMan->_defaultLayerStates.count(_id)>0 && _visible != _pLayerMan->_defaultLayerStates.at(_id))
			visBtnColor = toSFColor(style.Colors[ImGuiCol_ButtonActive]);
		if (ImGui::ImageButton("visible", _visible ? *_eyeOpenIcon : *_eyeClosedIcon, headerBtnSize, sf::Color::Transparent, visBtnColor))
		{
			_visible = !_visible;

			bool safe = true;
			// if any active state changes this layer's visibility, it's not safe to update the default
			int stateIdx = 0;
			for (auto& state : _pLayerMan->_states)
			{
				if (state._active == false)
					continue;

				{
					std::scoped_lock lockState(_pLayerMan->_stateLocks[stateIdx]);
					if (state._layerStates.count(_id) == 0u)
						continue;

					if (state._layerStates[_id] != StatesInfo::NoChange)
					{
						safe = false;
						break;
					}
				}
				++stateIdx;
			}
			if (safe)
				_pLayerMan->_defaultLayerStates[_id] = _visible;
		}
		ImGui::PopStyleColor();
		ToolTip(LangCStr("layer.VisibleTT"), &_pLayerMan->_appConfig->_hoverTimer);

		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0.25));
		ImGui::SameLine();
		if (ImGui::ImageButton("upbtn", *_upIcon, headerBtnSize, sf::Color::Transparent, btnColor))
			_pLayerMan->MoveLayerUp(this);
		ToolTip(LangCStr("layer.UpTT"), &_pLayerMan->_appConfig->_hoverTimer);

		ImGui::SameLine();
		if (ImGui::ImageButton("dnbtn", *_dnIcon, headerBtnSize, sf::Color::Transparent, btnColor))
			_pLayerMan->MoveLayerDown(this);
		ToolTip(LangCStr("layer.DownTT"), &_pLayerMan->_appConfig->_hoverTimer);

		ImGui::SameLine();
		if (ImGui::ImageButton("renamebtn", *_editIcon, headerBtnSize, sf::Color::Transparent, btnColor))
		{
			_renamingString = _name;
			_renamePopupOpen = true;
			_renameFirstOpened = true;
			ImGui::OpenPopup(LangCStr("rename.PopupTitle"));
			ImGui::SetNextWindowFocus();
		}
		ToolTip(LangCStr("layer.RenameTT"), &_pLayerMan->_appConfig->_hoverTimer);

		ImGui::SameLine();
		if (ImGui::ImageButton("dupebtn", *_dupeIcon, headerBtnSize, sf::Color::Transparent, btnColor))
		{
			allowContinue = false;
			_pLayerMan->AddLayer(this);
		}
		ToolTip(LangCStr("layer.DuplicateTT"), &_pLayerMan->_appConfig->_hoverTimer);
		ImGui::PopStyleColor();

		DrawRenamePopupGUI();

		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Button, { 0.5,0.1,0.1,1.0 });
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, { 0.8,0.2,0.2,1.0 });
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, { 0.8,0.4,0.4,1.0 });
		ImGui::PushStyleColor(ImGuiCol_Text, { 255 / 255,200 / 255,170 / 255, 1 });
		ImGui::PushID("deleteBtn"); {
			if (ImGui::ImageButton("delbtn", *_delIcon, headerBtnSize, sf::Color::Transparent, sf::Color(255, 200, 170)))
			{
				allowContinue = false;
				_pLayerMan->RemoveLayer(this);
			}
			ToolTip(LangCStr("layer.DeleteTT"), &_pLayerMan->_appConfig->_hoverTimer);
		}ImGui::PopID();//deletebtn

		ImGui::PopStyleColor(4);
		ImGui::PopStyleVar(2);

		ImGui::SetCursorPos(oldCursorPos);

		if (_inheritanceGraphOpen)
		{
			std::string graphName = LangStr("layer.GraphTitle") + " (" + _name + ")";
			if (!_inheritanceGraphWasOpen)
			{
				ImGui::SetNextWindowPos(_inheritanceGraphStartPos, 0, { 0,1 });
				ImGui::SetNextWindowFocus();
			}
			ImGui::SetNextWindowSizeConstraints({ ImGui::CalcTextSize(graphName.c_str()).x + ImGui::GetFrameHeight() * 2, 0 }, ImGui::GetWindowSize());

			if (ImGui::Begin(graphName.c_str(), 0, ImGuiWindowFlags_AlwaysAutoResize))
			{
				_inheritanceGraphWasOpen = true;

				float treeIndent = ImGui::GetFrameHeight() * 0.8;
				std::vector<LayerInfo*> layerParents = _lastCalculatedParents;
				for (int n = 0; n < layerParents.size(); n++)
				{
					ImGui::Indent(treeIndent);

					auto& graphLayer = *layerParents[n];
					bool vis = graphLayer.EvaluateLayerVisibility();
					ImVec4 col = graphLayer._id == _id ? style.Colors[ImGuiCol_ButtonActive] * ImVec4(2, 2, 2, 0.8) : (vis ? style.Colors[ImGuiCol_Text] : style.Colors[ImGuiCol_TextDisabled]);
					ImGui::PushStyleColor(ImGuiCol_Text, col);
					auto cursPos = ImGui::GetCursorScreenPos();
					if (ImGui::Selectable(graphLayer._name.c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups))
					{
						graphLayer._scrollToHere = true;
						if (graphLayer._inFolder != "")
							_pLayerMan->GetLayer(graphLayer._inFolder)->_scrollToHere = true;
					}
					ImGui::PopStyleColor();
					ToolTip(LangCStr("layer.GraphClickTT"), &_pLayerMan->_appConfig->_hoverTimer);

					if (n > 0)
					{
						auto* drawList = ImGui::GetWindowDrawList();
						cursPos.y += treeIndent / 2;
						cursPos.x -= treeIndent * 0.3f;
						ImVec2 linePos1 = { cursPos.x - treeIndent * 1.3f, cursPos.y };
						ImVec2 linePos2 = { linePos1.x, linePos1.y - treeIndent };
						ImVec2 points[3] = { linePos2, linePos1, cursPos };
						drawList->AddPolyline(points, 3, ImGui::ColorConvertFloat4ToU32(col), ImDrawFlags_None, 2.0);
					}
				}

				ImGui::Unindent(treeIndent * layerParents.size());

				if (ImGui::Button(LangCStr("common.Close")))
				{
					_inheritanceGraphOpen = false;
					_inheritanceGraphWasOpen = false;
				}
			}
			ImGui::End();
		}

	}ImGui::PopID();

	return allowContinue;
}

void LayerManager::LayerInfo::DrawTransformsGUI(float indentSize, ImGuiStyle& style)
{
	std::string title = _isFolder ? LangCStr("transform.FolderTransforms") : LangCStr("transform.Transforms");

	if (ImGui::CollapsingHeader(title.c_str(), ImGuiTreeNodeFlags_AllowOverlap))
	{
		BetterIndent(indentSize, "transforms" + _id);

		AddResetButton("pos", _pos, sf::Vector2f(0.0, 0.0), _pLayerMan->_appConfig, &style);
		float pos[2] = { _pos.x, _pos.y };
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * 30);
		if (Float2SliderDrag(LangCStr("transform.Pos", true), pos, -1000.0, 1000.f, "%.0f px", 0, _pLayerMan->_uiConfig->_numberEditType))
		{
			_pos.x = pos[0];
			_pos.y = pos[1];
		}

		ToolTip(LangCStr("transform.PosTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

		AddResetButton("rot", _rot, 0.0, _pLayerMan->_appConfig, &style);
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * 30);
		float rot = _rot;
		if (FloatSliderDrag(LangCStr("transform.Rot", true), &rot, -180.f, 180.f, "%.1f deg", 0, _pLayerMan->_uiConfig->_numberEditType))
			_rot = rot;
		ToolTip(LangCStr("transform.RotTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

		AddResetButton("scale", _scale, sf::Vector2f(1.0, 1.0), _pLayerMan->_appConfig, &style);
		float scale[2] = { _scale.x, _scale.y };
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * 30);
		if (Float2SliderDrag(LangCStr("transform.Scale", true), scale, 0.0, 5.f, "%.2f", 0, _pLayerMan->_uiConfig->_numberEditType))
		{
			if (!_keepAspect)
			{
				_scale.x = scale[0];
				_scale.y = scale[1];
			}
			else if (scale[0] != _scale.x)
			{
				_scale = { scale[0] , scale[0] };
			}
			else if (scale[1] != _scale.y)
			{
				_scale = { scale[1] , scale[1] };
			}
		}
		ToolTip(LangCStr("transform.ScaleTT"), &_pLayerMan->_appConfig->_hoverTimer, true);

		ImGui::Checkbox(LangCStr("transform.Constrain"), &_keepAspect);
		ToolTip(LangCStr("transform.ConstrainTT"), &_pLayerMan->_appConfig->_hoverTimer);

		if (!_isFolder)
		{
			ImGui::Checkbox(LangCStr("transform.RotateChildren"), &_passRotationToChildLayers);
			ToolTip(LangCStr("transform.RotateChildrenTT"), &_pLayerMan->_appConfig->_hoverTimer);

			sf::Vector2f spriteSize = _sprites[SP_IDLE]->Size();

			sf::Vector2<double> prevPivot = _pivot;
			AddResetButton("pivot", _pivot, sf::Vector2<double>(0.5, 0.5), _pLayerMan->_appConfig, &style);
			if (prevPivot != _pivot && _pLayerMan->_pivotPreservePosition)
				_pos += sf::Vector2f((_pivot - prevPivot) * sf::Vector2<double>(spriteSize) * sf::Vector2<double>(_scale));

			std::vector<float> pivot = { (float)_pivot.x * 100, (float)_pivot.y * 100 };
			std::string pivunit = "%";
			std::string pivfmt = "%.1f %%";
			float pivmax = 100.0;
			float pivmin = 0.0;
			if (_pivotPx)
			{
				pivunit = "px";
				pivfmt = "%.1f px";
				pivmax = Max(spriteSize.x, spriteSize.y);
				pivot = { (float)_pivot.x * spriteSize.x, (float)_pivot.y * spriteSize.y };
			}

			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - style.ItemSpacing.x * 45);
			if (Float2SliderDrag(LangCStr("transform.PivotPoint", true), pivot.data(), pivmin, pivmax, pivfmt.c_str(), 0, _pLayerMan->_uiConfig->_numberEditType))
			{
				sf::Vector2<double> prevPivot = _pivot;

				if (!_pivotPx)
				{
					_pivot.x = pivot[0] / 100;
					_pivot.y = pivot[1] / 100;
				}
				else
				{
					_pivot.x = pivot[0] / spriteSize.x;
					_pivot.y = pivot[1] / spriteSize.y;
				}

				if (_pLayerMan->_pivotPreservePosition)
				{
					sf::Vector2<double> pivotDiff = _pivot - prevPivot;
					sf::Vector2<double> pivotRotatedDiff = Rotate(pivotDiff, Deg2Rad(_rot));
					_pos += sf::Vector2f(pivotRotatedDiff * sf::Vector2<double>(spriteSize) * sf::Vector2<double>(_scale));
				}

			}
			ToolTip(LangCStr("transform.PivotPointTT"), &_pLayerMan->_appConfig->_hoverTimer, true);
			ImGui::SameLine();
			if (ImGui::Button(_pivotPx ? "px" : "%"))
			{
				_pivotPx = !_pivotPx;
			}
			ImGui::Checkbox(LangCStr("transform.PreservePos"), &_pLayerMan->_pivotPreservePosition);
			ToolTip(LangCStr("transform.PreservePosTT"), &_pLayerMan->_appConfig->_hoverTimer);

		}

		BetterUnindent("transforms" + _id);
	}
	else
	{
		ToolTip(LangCStr("transform.TransformsTT"), &_pLayerMan->_appConfig->_hoverTimer);
	}
}

void LayerManager::DrawTrackingGUI(LayerInfo::TrackingSettings* _trackingSettings, LayerInfo::TrackingMotion* _trackingMotion, float indentSize, LayerManager::LayerInfo::TrackingMode& trackingType, bool& useGlobalTracking, bool& useGlobalMotion, ImGuiStyle& style, LayerInfo* layer, bool isGlobalDialog)
{
	bool headerOpen = true;

	if (!isGlobalDialog)
		headerOpen = ImGui::CollapsingHeader(LangCStr("track.Tracking"), ImGuiTreeNodeFlags_AllowOverlap);

	if (headerOpen)
	{
		const sf::Vector2f halfFullscreen(_appConfig->_fullScrW / 2, _appConfig->_fullScrH / 2);
		if (_trackingSettings->_mouseNeutralPos == sf::Vector2f(-1.f, -1.f))
		{
			_trackingSettings->_mouseNeutralPos = halfFullscreen;
		}

		if (_trackingSettings->_mouseAreaSize == sf::Vector2f(-1.f, -1.f))
		{
			_trackingSettings->_mouseAreaSize = halfFullscreen;
		}

		if(layer)
			BetterIndent(indentSize, "tracking" + layer->_id);

		float widgetWidth = 0.7;

		if (!isGlobalDialog)
		{
			if (ImGui::BeginCombo(LangCStr("track.TrackingType", true), LangCStr(g_trackingNames[trackingType])))
			{

				if (ImGui::Selectable(LangCStr("track.Mouse", true), trackingType == LayerInfo::TRACKING_MOUSE))
					trackingType = LayerInfo::TRACKING_MOUSE;
				ToolTip(LangCStr("track.MouseTT"), &_appConfig->_hoverTimer);
				if (ImGui::Selectable(LangCStr("track.CtrlAxis", true), trackingType == LayerInfo::TRACKING_CONTROLLER))
					trackingType = LayerInfo::TRACKING_CONTROLLER;
				ToolTip(LangCStr("track.CtrlAxisTT"), &_appConfig->_hoverTimer);
				if (ImGui::Selectable(LangCStr("track.Combined", true), trackingType == LayerInfo::TRACKING_BOTH))
					trackingType = LayerInfo::TRACKING_BOTH;
				ToolTip(LangCStr("track.CombinedTT"), &_appConfig->_hoverTimer);
				ImGui::EndCombo();
			}

			if (layer && trackingType == LayerInfo::TRACKING_BOTH)
			{
				AddResetButton("mouseEffect", layer->_mouseEffect, 1.f, _appConfig, &style);
				FloatSliderDrag(LangCStr("track.MouseEffect", true), &layer->_mouseEffect, 0.f, 1.0f, "%.2f", 0, _uiConfig->_numberEditType);
				ToolTip(LangCStr("track.MouseEffectTT"), &_appConfig->_hoverTimer, true);

				AddResetButton("ctrlEffect", layer->_joypadEffect, 1.f, _appConfig, &style);
				FloatSliderDrag(LangCStr("track.CtrlEffect", true), &layer->_joypadEffect, 0.f, 1.0f, "%.2f", 0, _uiConfig->_numberEditType);
				ToolTip(LangCStr("track.CtrlEffectTT"), &_appConfig->_hoverTimer, true);
			}

			if (ImGui::Checkbox(LangCStr("track.GlobalTracking"), &useGlobalTracking))
			{
				if (useGlobalTracking)
					_trackingSettings = _globalTracking.get();
				else
					_trackingSettings = layer->_uniqueTracking.get();
			}
		}

		if (!useGlobalTracking || isGlobalDialog)
		{
			if (trackingType & LayerInfo::TRACKING_MOUSE)
			{
				ImGui::SeparatorText(LangCStr("track.Mouse"));

				auto trackCenter = halfFullscreen;
				auto distFactor = halfFullscreen;

				if (!isGlobalDialog)
				{
					trackCenter = _globalTracking->_mouseNeutralPos;
					distFactor = _globalTracking->_mouseAreaSize;
				}

				if (_trackingSettings->_mouseNeutralFollowsWindow)
				{
					auto size = _appConfig->_window.getSize();
					trackCenter = sf::Vector2f(size) * 0.5f;
				}

				bool updateNeeded = false;

				updateNeeded |= AddResetButton("neutralPos", _trackingSettings->_mouseNeutralPos, trackCenter, _appConfig, &style);
				updateNeeded |= ImGui::InputFloat2(LangCStr("track.NeutralPos"), &_trackingSettings->_mouseNeutralPos.x, "%.1f px", ImGuiInputTextFlags_CharsNoBlank);
				ToolTip(LangCStr("track.NeutralPosTT"), &_appConfig->_hoverTimer);

				updateNeeded |= ImGui::Checkbox(LangCStr("track.FollowWnd"), &_trackingSettings->_mouseNeutralFollowsWindow);
				ToolTip(LangCStr("track.FollowWndTT"), &_appConfig->_hoverTimer);

				updateNeeded |= AddResetButton("distFactor", _trackingSettings->_mouseAreaSize, distFactor, _appConfig, &style);
				updateNeeded |= ImGui::InputFloat2(LangCStr("track.DistFactor"), &_trackingSettings->_mouseAreaSize.x, "%.1f px", ImGuiInputTextFlags_CharsNoBlank);
				ToolTip(LangCStr("track.DistFactorTT"), &_appConfig->_hoverTimer);

				if (updateNeeded && isGlobalDialog)
				{
					_appConfig->_globalMouseNeutral = _trackingSettings->_mouseNeutralPos;
					_appConfig->_globalMouseBounds = _trackingSettings->_mouseAreaSize;
					_appConfig->_globalMouseNeutralFollows = _trackingSettings->_mouseNeutralFollowsWindow;
				}

			}

			if (trackingType & LayerInfo::TRACKING_CONTROLLER)
			{
				ImGui::SeparatorText(LangCStr("track.Controller"));

				if (ImGui::BeginCombo(LangCStr("track.CtrlSelect", true), LangCStr(g_trackingSelectNames[_trackingSettings->_trackingSelect])))
				{
					for (int csel = 0; csel < LayerInfo::TRACKINGSELECT_END; csel++)
					{
						if (ImGui::Selectable(LangCStr(g_trackingSelectNames[csel])))
						{
							_trackingSettings->_trackingSelect = (LayerInfo::TrackingControllerSelect)csel;
							if (_trackingSettings->_trackingSelect == LayerInfo::TRACKINGSELECT_FIRST)
								_trackingSettings->_trackingJoystick = { -1, GamePadID() };
						}
					}
					ImGui::EndCombo();
				}
				ToolTip(LangCStr("track.CtrlSelectTT"), &_appConfig->_hoverTimer);

				if (_trackingSettings->_trackingSelect == LayerInfo::TRACKINGSELECT_SPECIFIC)
				{
					std::stringstream comboname;
					comboname << _trackingSettings->_trackingJoystick.second.name;
					if (_trackingSettings->_trackingJoystick.second.alikeIdx > 0)
						comboname << " " << _trackingSettings->_trackingJoystick.second.alikeIdx;

					if (ImGui::BeginCombo(LangCStr("track.CtrlName", true), comboname.str().c_str()))
					{
						for (int ctrlr = 0; ctrlr < 8; ctrlr++)
						{
							if (sf::Joystick::isConnected(ctrlr))
							{
								std::stringstream name;
								auto ident = GamePad::getGamePads()[ctrlr];
								name << "[" << ctrlr << "] " << ident.name;
								if (ident.alikeIdx > 0)
									name << " " << ident.alikeIdx;

								if (ImGui::Selectable(name.str().c_str()))
								{
									_trackingSettings->_trackingJoystick.first = ctrlr;
									_trackingSettings->_trackingJoystick.second = ident;
								}
							}
						}
						ImGui::EndCombo();
					}
					ToolTip(LangCStr("track.CtrlNameTT"), &_appConfig->_hoverTimer);
				}

				if (ImGui::BeginCombo(LangCStr("track.CtrlAxis", true), LangCStr(g_trackingAxisNames[_trackingSettings->_trackingAxis])))
				{
					for (int ax = 0; ax < LayerInfo::AXIS_END; ax++)
					{
						if (ImGui::Selectable(LangCStr(g_trackingAxisNames[ax])))
						{
							_trackingSettings->_trackingAxis = (LayerInfo::TrackingAxis)ax;
						}
					}
					ImGui::EndCombo();
				}
				ToolTip(LangCStr("track.CtrlAxisSelectTT"), &_appConfig->_hoverTimer);

				const float deadzoneReset = isGlobalDialog ? 0.f : _globalTracking->_axisDeadzone;
				AddResetButton("axisDeadzone", _trackingSettings->_axisDeadzone, deadzoneReset, _appConfig, &style);
				if (FloatSliderDrag(LangCStr("track.Deadzone", true), &_trackingSettings->_axisDeadzone, 0.f, 0.99f, "%.2f", 0, _uiConfig->_numberEditType))
					_trackingSettings->_axisDeadzone = Clamp(_trackingSettings->_axisDeadzone, 0.0f, 0.99f);
				ToolTip(LangCStr("track.DeadzoneTT"), &_appConfig->_hoverTimer, true);

				if (Float2SliderDrag(LangCStr("track.AxisRangeH", true), &_trackingSettings->_axisRangeH.x, -1.0f, 1.0f, "%.3f", 0, _uiConfig->_numberEditType))
				{
					_trackingSettings->_axisRangeH = Clamp(_trackingSettings->_axisRangeH, -1.f, 1.f);
				}
				ToolTip(LangCStr("track.AxisRangeHTT"), &_appConfig->_hoverTimer, true);

				if (Float2SliderDrag(LangCStr("track.AxisRangeV", true), &_trackingSettings->_axisRangeV.x, -1.0f, 1.0f, "%.3f", 0, _uiConfig->_numberEditType))
				{
					_trackingSettings->_axisRangeV = Clamp(_trackingSettings->_axisRangeV, -1.f, 1.f);
				}
				ToolTip(LangCStr("track.AxisRangeVTT"), &_appConfig->_hoverTimer, true);
			}
		}

		ImGui::SeparatorText(LangCStr("track.Motion"));

		if (!isGlobalDialog && ImGui::Checkbox(LangCStr("track.GlobalMotion"), &useGlobalMotion))
		{
			if (useGlobalMotion)
				_trackingMotion = _globalTrackingMotion.get();
			else
				_trackingMotion = layer->_uniqueTrackingMotion.get();
		}

		if(!useGlobalMotion || isGlobalDialog)
		{
			const float smoothReset = isGlobalDialog ? 0.2f : _globalTrackingMotion->_trackingSmooth;
			AddResetButton("trackingSmooth", _trackingMotion->_trackingSmooth, smoothReset, _appConfig, &style);
			FloatSliderDrag(LangCStr("track.Smooth", true), &_trackingMotion->_trackingSmooth, 0.f, 1.f, "%.2f", ImGuiInputTextFlags_CharsNoBlank, _uiConfig->_numberEditType);
			ToolTip(LangCStr("track.SmoothTT"), &_appConfig->_hoverTimer);

			const sf::Vector2f moveReset = isGlobalDialog ? sf::Vector2f(50.f, 50.f) : _globalTrackingMotion->_trackingMoveLimits;
			AddResetButton("moveLimits", _trackingMotion->_trackingMoveLimits, moveReset, _appConfig, &style);
			Float2SliderDrag(LangCStr("track.MoveLimits", true), &_trackingMotion->_trackingMoveLimits.x, -halfFullscreen.x, halfFullscreen.x, "%.1f px", 0, _uiConfig->_numberEditType);
			ToolTip(LangCStr("track.MoveLimitsTT"), &_appConfig->_hoverTimer, true);

			const sf::Vector2f rotReset = isGlobalDialog ? sf::Vector2f(0.f, 0.f) : _globalTrackingMotion->_trackingRotation;
			AddResetButton("rotLimits", _trackingMotion->_trackingRotation, rotReset, _appConfig, &style);
			Float2SliderDrag(LangCStr("track.RotLimits", true), &_trackingMotion->_trackingRotation.x, -180.f, 180.f, "%.1f deg", 0, _uiConfig->_numberEditType);
			ToolTip(LangCStr("track.RotLimitsTT"), &_appConfig->_hoverTimer, true);

			ImGui::Separator();

			if (ImGui::BeginCombo(LangCStr("track.ScaleType", true), LangCStr(g_trackingScaleNames[_trackingMotion->_trackingScaleMode])))
			{
				for (int sm = 0; sm < LayerInfo::TRACKINGSCALE_END; sm++)
				{
					if (ImGui::Selectable(LangCStr(g_trackingScaleNames[sm])))
					{
						_trackingMotion->_trackingScaleMode = (LayerInfo::TrackingScaleMode)sm;

						if ((_trackingMotion->_trackingScaleMode & LayerInfo::TRACKINGSCALE_SPLIT) == 0)
						{
							_trackingMotion->_trackingScaleHorizontal = { _trackingMotion->_trackingScaleHorizontal.x, _trackingMotion->_trackingScaleHorizontal.x };
							_trackingMotion->_trackingScaleVertical = { _trackingMotion->_trackingScaleVertical.y, _trackingMotion->_trackingScaleVertical.y };
						}
					}
				}
				ImGui::EndCombo();
			}
			ToolTip(LangCStr("track.ScaleTypeTT"), &_appConfig->_hoverTimer);

			if ((_trackingMotion->_trackingScaleMode & LayerInfo::TRACKINGSCALE_SPLIT) == 0)
			{
				sf::Vector2f uniformScale = { _trackingMotion->_trackingScaleHorizontal.x, _trackingMotion->_trackingScaleVertical.x };
				const sf::Vector2f reset = isGlobalDialog ? sf::Vector2f(0.f, 0.f) : sf::Vector2f(_globalTrackingMotion->_trackingScaleHorizontal.x, _globalTrackingMotion->_trackingScaleVertical.x );

				bool scalereset = AddResetButton("scaleLimits", uniformScale, reset, _appConfig, &style);
				if (Float2SliderDrag(LangCStr("transform.Scale", true), &uniformScale.x, -2.f, 2.f, "%.3f", 0, _uiConfig->_numberEditType) || scalereset)
				{
					_trackingMotion->_trackingScaleHorizontal = { uniformScale.x, uniformScale.x };
					_trackingMotion->_trackingScaleVertical = { uniformScale.y, uniformScale.y };
				}
				ToolTip(LangCStr("track.ScaleTT"), &_appConfig->_hoverTimer, true);
			}
			else
			{
				const sf::Vector2f limitsHReset = isGlobalDialog ? sf::Vector2f(0.f, 0.f) : _globalTrackingMotion->_trackingScaleHorizontal;

				AddResetButton("scaleLimitsHoriz", _trackingMotion->_trackingScaleHorizontal, limitsHReset, _appConfig, &style);
				Float2SliderDrag(LangCStr("track.ScaleH", true), &_trackingMotion->_trackingScaleHorizontal.x, -2.f, 2.f, "%.3f", 0, _uiConfig->_numberEditType);
				ToolTip(LangCStr("track.ScaleHTT"), &_appConfig->_hoverTimer, true);

				const sf::Vector2f limitsVReset = isGlobalDialog ? sf::Vector2f(0.f, 0.f) : _globalTrackingMotion->_trackingScaleVertical;

				AddResetButton("scaleLimitsVert", _trackingMotion->_trackingScaleVertical, limitsVReset, _appConfig, &style);
				Float2SliderDrag(LangCStr("track.ScaleV", true), &_trackingMotion->_trackingScaleVertical.x, -2.f, 2.f, "%.3f", 0, _uiConfig->_numberEditType);
				ToolTip(LangCStr("track.ScaleVTT"), &_appConfig->_hoverTimer, true);

			}

			std::vector<SwapButtonDef> magBtns = {
				{ LangCStr("track.MagDir"), LangCStr("track.MagDirTT"), 0 },
				{ LangCStr("track.MagAbs"), LangCStr("track.MagAbsTT"), 1 }
			};

			SwapButtons(LangCStr("track.Magnitude"), magBtns, _trackingMotion->_trackingScaleAbsolute, &_appConfig->_hoverTimer, true);

			ImGui::Checkbox(LangCStr("track.ClampScale"), &_trackingMotion->_clampTrackingScale);
			ToolTip(LangCStr("track.ClampScaleTT"), &_appConfig->_hoverTimer);

			if (_trackingMotion->_clampTrackingScale)
			{
				const sf::Vector2f scaleReset = isGlobalDialog ? sf::Vector2f(-2.f, 2.f) : _globalTrackingMotion->_trackingScaleClamp;

				AddResetButton("scaleClamp", _trackingMotion->_trackingScaleClamp, scaleReset, _appConfig, &style);
				Float2SliderDrag(LangCStr("track.ScaleClamp", true), &_trackingMotion->_trackingScaleClamp.x, -2.f, 2.f, "%.3f", 0, _uiConfig->_numberEditType);
				ToolTip(LangCStr("track.ScaleClampTT"), &_appConfig->_hoverTimer, true);
			}

			ImGui::Separator();

			ImGui::Checkbox(LangCStr("track.Elliptical"), &_trackingMotion->_followElliptical);
			ToolTip(LangCStr("track.EllipticalTT"), &_appConfig->_hoverTimer);

			ImGui::Checkbox(LangCStr("track.VisibleOnly"), &_trackingMotion->_trackingOffWhenHidden);
			ToolTip(LangCStr("track.VisibleOnlyTT"), &_appConfig->_hoverTimer);
		}

		if(layer)
			BetterUnindent("tracking" + layer->_id);
	}
}

static int ImGuiTextResizeCallback(ImGuiInputTextCallbackData* data)
{
	if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
	{
		std::string* my_str = (std::string*)data->UserData;
		IM_ASSERT(my_str->data()  == data->Buf);
		my_str->resize(data->BufSize); // NB: On resizing calls, generally data->BufSize == data->BufTextLen + 1
		data->Buf = my_str->data();
	}
	return 0;
}

void LayerManager::LayerInfo::LayerSelectCombo(const char* comboID, std::string& selectedName, std::string& selectID, std::function<bool(const LayerManager::LayerInfo&)>& comboFilter, std::vector<std::string>* multiselect)
{
	const float& uiScale = _pLayerMan->_appConfig->scalingFactor;
	const float& UIUnit = ImGui::GetFrameHeightWithSpacing();

	if (ImGui::BeginCombo(comboID, ANSIToUTF8(selectedName).c_str(), ImGuiComboFlags_HeightLargest))
	{
		float comboW = ImGui::GetContentRegionAvail().x;
		float btnW = comboW;
		if (multiselect)
			btnW -= UIUnit * 2;

		int itemCount = _pLayerMan->_layers.size();
		if (_pLayerMan->_comboLengths.count(comboID))
			itemCount = _pLayerMan->_comboLengths[comboID];

		float comboH = UIUnit * Min(10.f, 1.04f*itemCount + 2.f) + ImGui::GetStyle().FramePadding.y*2;

		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0, uiScale });

		int btnIdx = 0;

		if (ImGui::BeginTable("##comboTable", 1, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_ScrollY, {comboW, comboH}))
		{
			ImGui::TableSetupColumn("##content");
			ImGui::TableSetupScrollFreeze(0, 1);

			ImGui::TableNextColumn();

			if (_pLayerMan->_comboSearchStrings.count(comboID) == 0)
				_pLayerMan->_comboSearchStrings[comboID] = "";

			//ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
			ImGui::InputTextEx("##search", LangCStr("layerSelect.Search"), _pLayerMan->_comboSearchStrings[comboID].data(), _pLayerMan->_comboSearchStrings[comboID].size() + 1, ImVec2(-1, UIUnit), ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackResize, ImGuiTextResizeCallback, (void*)(&_pLayerMan->_comboSearchStrings[comboID]));

			bool offClicked = false;
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.3,0,0,1.0));
			if (selectID == "")
				offClicked = ImGui::Button(LangCStr("layerSelect.Off"), { btnW, UIUnit});
			else
				offClicked = LesserButton(LangCStr("layerSelect.Off"), { btnW, UIUnit}, false);
			ImGui::PopStyleColor();
			if (offClicked)
			{
				selectID = "";
				if (multiselect)
					multiselect->clear();
				ImGui::CloseCurrentPopup();
			}


			ImGui::TableNextRow();
			ImGui::TableNextColumn();

			int layerCount = 0;
			for (auto& layer : _pLayerMan->GetLayers())
			{
				bool searchFound = true;
				if (_pLayerMan->_comboSearchStrings[comboID][0] != 0)
					if (caseInsensitiveSubstringSearch(layer._name, _pLayerMan->_comboSearchStrings[comboID].c_str()))
						searchFound = true;
					else
						searchFound = false;

				if (comboFilter(layer) && searchFound)
				{
					layerCount++;

					bool customColor = layer._layerColor != ImVec4(0, 0, 0, 0);
					if (customColor)
						ImGui::PushStyleColor(ImGuiCol_Button, layer._layerColor);

					ImGui::PushID(btnIdx++);

					ImVec2 beforeBtnPos = ImGui::GetCursorPos();
					bool selected = false;

					if (multiselect)
					{
						selected = std::find(multiselect->begin(), multiselect->end(), layer._id) != multiselect->end();
					}
					else
						selected = selectID == layer._id;

					bool clicked = false;
					if (selected)
					{
						clicked = ImGui::Button(ANSIToUTF8(layer._name).c_str(), { btnW, UIUnit });
						if (clicked) 
							selected = false;
					}
					else
					{
						clicked = LesserButton(ANSIToUTF8(layer._name).c_str(), { btnW, UIUnit }, false);
						if (clicked) 
							selected = true;
					}

					if (multiselect)
					{
						ImGui::SameLine();
						bool tmpMultiSelectOn = selected;
						if (ImGui::Checkbox(ANSIToUTF8("##" + layer._name + "check").c_str(), &tmpMultiSelectOn))
						{
							clicked = true;
							selected = tmpMultiSelectOn;
						}
					}

					ImGui::PopID();

					if (customColor)
						ImGui::PopStyleColor();

					if (clicked)
					{
						if (multiselect)
						{
							if(selected && std::find(multiselect->begin(), multiselect->end(), layer._id) == multiselect->end())
								multiselect->push_back(layer._id);
							else if (!selected)
							{
								auto foundit = std::find(multiselect->begin(), multiselect->end(), layer._id);
								if (foundit != multiselect->end())
									multiselect->erase(foundit);
							}
						}
						else
						{
							selectID = layer._id;
							ImGui::CloseCurrentPopup();
						}
					}
				}
			}

			_pLayerMan->_comboLengths[comboID] = layerCount;

			ImGui::EndTable();
		}

		ImGui::PopStyleVar(2);
		ImGui::EndCombo();
	}
}

void LayerManager::LayerInfo::DrawRenamePopupGUI()
{
	auto uiUnit = ImGui::GetFrameHeightWithSpacing();

	if (ImGui::BeginPopupModal(LangCStr("rename.PopupTitle"), 0, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus))
	{
		ImGui::SetWindowSize({ uiUnit*12,uiUnit*12 });

		ImGui::PopStyleVar(2);

		char inputStr[32] = " ";
		ANSIToUTF8(_renamingString).copy(inputStr, 32);
		if (_renameFirstOpened)
		{
			ImGui::BringWindowToFocusFront(ImGui::GetCurrentWindow());
			ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
			ImGui::SetKeyboardFocusHere();
			_renameFirstOpened = false;
		}

		bool edited = false;
		if (ImGui::InputText("##renamebox", inputStr, 32, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue))
		{
			edited = true;
		}
		_renamingString = UTF8ToANSI(inputStr);
		ImGui::SameLine();

		bool saved = ImGui::Button(LangCStr("common.Save"));

		ImGui::Separator();

		if (ImGui::BeginTable("colorPickerTable", 8, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadInnerX))
		{
			float fp = ImGui::GetStyle().FramePadding.y;
			ImVec2 btnSize = { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
			sf::Vector2f imgBtnSize = { ImGui::GetFrameHeight() - fp * 2,ImGui::GetFrameHeight() - fp * 2 };
			auto textCol = toSFColor(ImGui::GetStyleColorVec4(ImGuiCol_Text));

			ImGui::TableNextColumn();

			ImVec2 colPos = ImGui::GetCursorPos();
			if (ImGui::ColorButton("delbtn", ImGui::GetStyleColorVec4(ImGuiCol_Header), ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0, 0, 0, 0 };

			ImGui::SetCursorPos(colPos + ImVec2(fp, fp));
			ImGui::Image(*_delIcon, imgBtnSize, textCol);


			ImGui::TableNextColumn();
			colPos = ImGui::GetCursorPos();
			if (ImGui::ColorEdit3("##customCol", &_layerColor.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoInputs))
				_layerColor.w = 1.f;

			ImGui::SetCursorPos(colPos + ImVec2(fp, fp));
			ImGui::Image(*_editIcon, imgBtnSize, textCol);

			ImGui::TableNextColumn();
			if (ImGui::ColorButton("red", { 0.5, 0.0, 0.1, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.5, 0.0, 0.1, 1 };
			ImGui::TableNextColumn();
			if (ImGui::ColorButton("yellow", { 0.5, 0.35, 0.1, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.5, 0.35, 0.1, 1 };
			ImGui::TableNextColumn();
			if (ImGui::ColorButton("green", { 0.1, 0.4, 0.1, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.1, 0.4, 0.1, 1 };
			ImGui::TableNextColumn();
			if (ImGui::ColorButton("cyan", { 0.1, 0.4, 0.4, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.1, 0.4, 0.4, 1 };
			ImGui::TableNextColumn();
			if (ImGui::ColorButton("blue", { 0.1, 0.2, 0.5, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.1, 0.2, 0.5, 1 };
			ImGui::TableNextColumn();
			if (ImGui::ColorButton("magenta", { 0.5, 0.1, 0.4, 1 }, ImGuiColorEditFlags_NoTooltip, btnSize))
				_layerColor = { 0.5, 0.1, 0.4, 1 };


			ImGui::EndTable();
		}

		ImGui::SeparatorText(LangCStr("lm.Tags"));

		auto uiTagSet = _tags;
		int tagCount = 0;
		float lastCursorPos = ImGui::GetCursorPos().x;
		for (auto& tag : uiTagSet)
		{
			std::string tagLabel(tag);
			float textWidth = ImGui::CalcTextSize(tagLabel.c_str()).x;
			if (tagCount > 0 && (ImGui::GetContentRegionAvail().x- lastCursorPos) > textWidth)
				ImGui::SameLine();

			lastCursorPos = ImGui::GetCursorPos().x + textWidth;

			if (ImGui::Button(tagLabel.c_str()))
			{
				_tags.erase(tag);
			}
			tagCount++;
		}

		if (ImGui::Button("+"))
		{
			_addingTag = true;
			tagBuf[0] = 0;
			ImGui::SetKeyboardFocusHere(); // actually sets it to the next element which is the textbox
		}
		
		if (_addingTag)
		{
			bool editBoxConfirm = ImGui::InputText("##inputTagTxt", tagBuf, 256, ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine(0);

			if (editBoxConfirm)
			{
				_addingTag = false;
				_tags.insert(tagBuf);
				_pLayerMan->_tagList[tagBuf] = true;
				_pLayerMan->_tagDefaults[tagBuf] = true;
				_pLayerMan->_tagFilters[tagBuf] = false;
			}

			if (_addingTag && _pLayerMan->_tagList.size() > 0)
			{
				if(!ImGui::IsPopupOpen("##inputTag"))
					ImGui::OpenPopup("##inputTag");
				
				ImGui::SetNextWindowPos(ImGui::GetCursorScreenPos());
			}

			if(ImGui::BeginPopup("##inputTag", ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysVerticalScrollbar ))
			{
				ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
				for (auto& t : _pLayerMan->_tagList)
				{
					if (tagBuf == "" || t.first.find(std::string(tagBuf)) == 0)
					{
						if (ImGui::Selectable(t.first.c_str(), false)) {
							_tags.insert(t.first);
							_addingTag = false;
						}
					}
				}

				if (editBoxConfirm)
					ImGui::CloseCurrentPopup();

				ImGui::EndPopup();
			}
		}

		if (saved || edited)
		{
			_renamePopupOpen = false;
			_name = _renamingString;
			ImGui::CloseCurrentPopup();
		}

		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { 0,0 });
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });

		ImGui::EndPopup();
	}
}

void LayerManager::LayerInfo::SpriteSelectGUI(SpriteType UISprite, float imgBtnWidth, float animBtnWidth, sf::Color& btnColor, float uiScale, bool minimised, bool disableTint)
{

	std::string spriteTitle = LangCStr(g_spriteNames[UISprite]);
	std::string sectionID = std::string(spriteTitle) + "import";
	std::string imgID = std::string(spriteTitle) + "imgbtn";
	std::string animID = std::string(spriteTitle) + "animbtn";
	std::string tintid = "##" + std::string(spriteTitle) + "tint";
	std::string offsetID = std::string(spriteTitle) + "offsetbtn";
	std::string fileID = std::string(spriteTitle) + "importfile";


	if (!minimised)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::Text(spriteTitle.c_str());
	}

	ImGui::PushID(sectionID.c_str()); {
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 1,1 });

		ImageBrowsePreviewBtn(_sprites[UISprite].importOpen, imgID.c_str(), imgBtnWidth, _sprites[UISprite].path, _sprites[UISprite].get());
		auto filePathPos = ImGui::GetCursorPos();

		ImGui::SameLine();
		auto offsetBtnPos = ImGui::GetCursorPos();
		ImGui::PushID(animID.c_str()); {
			_sprites[UISprite].spriteOpen |= ImGui::ImageButton(animID.c_str(), *_animIcon, sf::Vector2f(animBtnWidth, animBtnWidth), sf::Color::Transparent, btnColor);
			ToolTip(LangCStr("sprite.AnimBtnTT"), &_pLayerMan->_appConfig->_hoverTimer);
			AnimPopup(*_sprites[UISprite], _sprites[UISprite].spriteOpen, _sprites[UISprite].oldSpriteOpen);
		}ImGui::PopID();

		offsetBtnPos.y += ImGui::GetFrameHeightWithSpacing() * 1.2;
		ImGui::SetCursorPos(offsetBtnPos);
		ImGui::BeginDisabled(disableTint);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { uiScale * 4.15f, uiScale * 4.1f });
		ImGui::ColorEdit4(tintid.c_str(), &_sprites[UISprite].tint.x, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_NoInputs);
		ImGui::PopStyleVar();//ImGuiStyleVar_FramePadding
		ImGui::SetCursorPos(offsetBtnPos + ImVec2(uiScale*1, uiScale * 1));
		sf::Color tintBtnCol = btnColor;
		if (Luminosity(_sprites[UISprite].tint) > 0.5)
			tintBtnCol = toSFColor(toImVec4(tintBtnCol) * ImVec4(0.3, 0.3, 0.3, 1));
		ImGui::Image(*_dropIcon, sf::Vector2f(animBtnWidth, animBtnWidth), tintBtnCol);
		ImGui::EndDisabled();

		if (UISprite != SP_IDLE)
		{
			offsetBtnPos.y += ImGui::GetFrameHeightWithSpacing() * 1.2;
			ImGui::SetCursorPos(offsetBtnPos);
			ImGui::PushID(offsetID.c_str()); {
				_sprites[UISprite].offsetOpen |= ImGui::ImageButton(offsetID.c_str(), *_moveIcon, sf::Vector2f(animBtnWidth, animBtnWidth), sf::Color::Transparent, btnColor);
				ToolTip(LangCStr("sprite.OffsetBtnTT"), &_pLayerMan->_appConfig->_hoverTimer);
				OffsetPopup(*_sprites[UISprite], _sprites[UISprite].offsetOpen, _sprites[UISprite].oldOffsetOpen);
			}ImGui::PopID();
		}
		
		ImGui::PopStyleVar();//ImGuiStyleVar_FramePadding

		ImGui::SetCursorPos(filePathPos);
		ImGui::PushID(fileID.c_str()); {
			char filepathbuf[MAX_PATH] = {};
			ANSIToUTF8(_sprites[UISprite].path).copy(filepathbuf, MAX_PATH);
			ImGui::SetNextItemWidth(-1);
			if (ImGui::InputText("", filepathbuf, MAX_PATH, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_ElideLeft))
			{
				_sprites[UISprite].path = UTF8ToANSI(filepathbuf);
				if (_sprites[UISprite].path == "")
					_sprites[UISprite]->Clear();
				else
				{
					_sprites[UISprite]->LoadFromTexture(_pLayerMan->_textureMan, _sprites[UISprite].path, 1, 1, 1, 1, { -1,-1 }, &_pLayerMan->_errorMessage);
					_sprites[UISprite]->setSmooth(_scaleFiltering);

					_sprites[UISprite]->ClearOptimised();
				}
			}
		}ImGui::PopID();
		ToolTip(LangCStr("sprite.PathTT"), &_pLayerMan->_appConfig->_hoverTimer);


	}ImGui::PopID();
}

void LayerManager::LayerInfo::ImageBrowsePreviewBtn(bool& openFlag, const char* btnname, float imgBtnWidth, std::string& path, SpriteSheet* sprite)
{
	bool emptyTex = !sprite->HasTexture();
	sf::Color btnCol = emptyTex ? toSFColor(ImGui::GetStyleColorVec4(ImGuiCol_Text)) : sf::Color::White;
	sf::Texture* btnIcon = emptyTex ? _emptyIcon : sprite->getTexture();

	bool reloading = false;
	if (btnIcon == nullptr)
	{
		reloading = true;
		btnIcon = _reloadIcon;
	}

	static imgui_ext::file_browser_modal fileBrowserIdle("Import Sprite");
	if (fileBrowserIdle.GetLastChosenDir() == "")
		fileBrowserIdle.SetStartingDir(_pLayerMan->_loadedXMLAbsDirectory);
	else
		fileBrowserIdle.SetStartingDir(fileBrowserIdle.GetLastChosenDir());

	ImGui::BeginDisabled(reloading);
	openFlag = ImGui::ImageButton(btnname, *btnIcon, { imgBtnWidth,imgBtnWidth }, sf::Color::Transparent, btnCol);

	std::error_code ec;
	fs::path browsePath = path;
	if (path != "")
	{
		_pLayerMan->ResolveAbsolutePath(browsePath);
	}

	ToolTip("Browse for an image file", &_pLayerMan->_appConfig->_hoverTimer);
	if (openFlag && sprite->HasTexture())
		fileBrowserIdle.SetStartingDir(browsePath.string());

	if(openFlag)
		_spriteBrowsePath = browsePath.string();

	if (fileBrowserIdle.render(openFlag, _spriteBrowsePath))
	{
		if (_spriteBrowsePath == "")
			sprite->Clear();
		else
		{
			sprite->LoadFromTexture(_pLayerMan->_textureMan, _spriteBrowsePath, 1, 1, 1, 1, { -1, -1 }, &_pLayerMan->_errorMessage);
			sprite->setSmooth(_scaleFiltering);

			sprite->ClearOptimised();
		}

		path = _spriteBrowsePath;
	}
	ImGui::EndDisabled();
}

void LayerManager::LayerInfo::DrawThresholdBar(float thresholdLevel, float thresholdTrigger, ImVec2& barPos, float uiScale, float barWidth)
{
	sf::Color barHighlight(60, 140, 60, 255);
	sf::Color barBg(20, 60, 20, 255);
	if (thresholdLevel < 0.001 || thresholdLevel < thresholdTrigger)
	{
		barHighlight = sf::Color(140, 60, 60, 255);
		barBg = sf::Color(60, 20, 20, 255);
	}

	auto drawList = ImGui::GetWindowDrawList();

	sf::Vector2f topLeft = { barPos.x, barPos.y };
	//float barWidth = (ImGui::GetWindowWidth() - topLeft.x) - 148;
	float barHeight = 10 * uiScale;
	ImVec2 volumeBarTL = { topLeft.x, topLeft.y };
	ImVec2 volumeBarBR = { volumeBarTL.x + barWidth, volumeBarTL.y + barHeight };
	float activeBarWidth = barWidth * thresholdLevel;
	ImVec2 activeBarBarBR = { volumeBarTL.x + activeBarWidth, volumeBarTL.y + barHeight };
	drawList->AddRectFilled(volumeBarTL, volumeBarBR, toImColor(barBg), 3 * uiScale);
	drawList->AddRectFilled(volumeBarTL, activeBarBarBR, toImColor(barHighlight), 3 * uiScale);
	float rootThresh = thresholdTrigger;
	float thresholdPos = barWidth * rootThresh;
	ImVec2 thresholdBarTL = { topLeft.x + thresholdPos, topLeft.y - 3 * uiScale };
	ImVec2 thresholdBarBR = { thresholdBarTL.x + 2 * uiScale, thresholdBarTL.y + barHeight + 5 * uiScale };
	drawList->AddRectFilled(thresholdBarTL, thresholdBarBR, ImColor(200, 150, 80));
}

void LayerManager::LayerInfo::AnimPopup(SpriteSheet& anim, bool& open, bool& oldOpen)
{
	float uiScale = _pLayerMan->_appConfig->scalingFactor;

	if (open != oldOpen)
	{
		oldOpen = open;

		if (open)
		{
			ImGui::SetNextWindowPos({ _pLayerMan->_appConfig->_scrW / 2 - 200 * uiScale, _pLayerMan->_appConfig->_scrH / 2 - 120 * uiScale });
			ImGui::SetNextWindowSize({ 400 * uiScale, -1 });
			ImGui::OpenPopup(LangCStr("anim.PopupTitle"));

			auto gridSize = anim.GridSize();
			_animGrid = { gridSize.x, gridSize.y };
			_animFCount = anim.FrameCount();
			_animFPS = anim.FPS();
			_animLoop = anim._loop;
			anim._frameSizeSetting = { anim.Size().x, anim.Size().y };
		}
		else
		{
			//closed
			SyncAnims(_animsSynced);
		}
	}

	if (ImGui::BeginPopupModal(LangCStr("anim.PopupTitle"), &open))
	{
		ImGui::SetWindowSize({ 400 * uiScale, -1 });

		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { uiScale * 3, uiScale * 3 });

		ImGui::Columns(2, 0, false);
		ImGui::PushStyleColor(ImGuiCol_Text, { 0.4,0.4,0.4,1 });
		ImGui::TextWrapped(LangCStr("anim.HelpTxt"));
		ImGui::PopStyleColor();
		ImGui::NextColumn();
		if (ImGui::Button(LangCStr("anim.SpriteToolLink")))
		{
			OsOpenInShell("https://www.finalparsec.com/tools/sprite_sheet_maker");
		}
		ImGui::Columns();

		ImGui::Separator();

		ImGui::PushItemWidth(120 * uiScale);

		AddResetButton("gridreset", _animGrid, std::vector<int>( anim.GridSize().x, anim.GridSize().y ), _pLayerMan->_appConfig);
		if (ImGui::InputInt2(LangCStr("anim.GridSize"), _animGrid.data()))
		{
			if (_animGrid[0] != anim.GridSize().x || _animGrid[1] != anim.GridSize().y)
			{
				_animFCount = _animGrid[0] * _animGrid[1];
				anim._frameSizeSetting = { -1,-1 };
			}
		}
		ToolTip(LangCStr("anim.GridSizeTT"), &_pLayerMan->_appConfig->_hoverTimer);

		AddResetButton("fcountreset", _animFCount, anim.FrameCount(), _pLayerMan->_appConfig);
		ImGui::InputInt(LangCStr("anim.FrameCount"), &_animFCount, 0, 0);
		ToolTip(LangCStr("anim.FrameCountTT"), &_pLayerMan->_appConfig->_hoverTimer);

		AddResetButton("fpsreset", _animFPS, anim.FPS(), _pLayerMan->_appConfig, nullptr, !anim.IsSynced());
		ImGui::BeginDisabled(anim.IsSynced());
		ImGui::InputFloat(LangCStr("anim.FPS"), &_animFPS, 1, 1, "%.1f");
		ImGui::EndDisabled();

		AddResetButton("framereset", anim._frameSizeSetting, sf::Vector2f(-1, -1 ), _pLayerMan->_appConfig);
		ImGui::InputFloat2(LangCStr("anim.FrameSize"), &anim._frameSizeSetting.x);
		ToolTip(LangCStr("anim.FrameSizeTT"), &_pLayerMan->_appConfig->_hoverTimer);

		bool sync = _animsSynced;
		if (ImGui::Checkbox(LangCStr("anim.Sync"), &sync))
		{
			_animsSynced = sync;
		}
		ToolTip(LangCStr("anim.SyncTT"), &_pLayerMan->_appConfig->_hoverTimer);

		bool loop = _animLoop;
		if (ImGui::Checkbox(LangCStr("anim.Loop"), &loop))
		{
			_animLoop = loop;
		}
		ToolTip(LangCStr("anim.LoopTT"), &_pLayerMan->_appConfig->_hoverTimer);

		ImGui::Separator();

		if (LesserButton(LangCStr("common.Cancel")))
		{
			open = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();

		if (ImGui::Button(LangCStr("common.Save")))
		{
			anim.SetAttributes(_animFCount, _animGrid[0], _animGrid[1], _animFPS, anim._frameSizeSetting );
			anim._loop = _animLoop;
			open = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::PopItemWidth();

		ImGui::PopStyleVar();

		ImGui::EndPopup();
	}
}

void LayerManager::LayerInfo::OffsetPopup(SpriteSheet& sprite, bool& open, bool& oldOpen)
{
	float uiScale = _pLayerMan->_appConfig->scalingFactor;

	if (open != oldOpen)
	{
		oldOpen = open;

		if (open)
		{

			ImGui::SetNextWindowPos({ _pLayerMan->_appConfig->_scrW / 2 - 200 * uiScale, _pLayerMan->_appConfig->_scrH / 2 - 120 * uiScale });
			ImGui::SetNextWindowSize({ 400 * uiScale, -1 });
			ImGui::OpenPopup(LangCStr("offset.PopupTitle"));
		}
		else
		{
			//closed
		}
	}

	if (ImGui::BeginPopupModal(LangCStr("offset.PopupTitle"), &open))
	{
		ImGui::SetWindowSize({ 400 * uiScale, -1 });
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { uiScale * 3, uiScale * 3 });

		ImGui::PushItemWidth(120 * uiScale);
		AddResetButton("offsetreset", sprite._offsetFromIdle, sf::Vector2f( 0, 0 ), _pLayerMan->_appConfig);
		Float2SliderDrag(LangCStr("offset.IdleOffset", true), &sprite._offsetFromIdle.x, -1000, 1000, "%.1f", 0, _pLayerMan->_uiConfig->_numberEditType);
		ToolTip(LangCStr("offset.IdleOffsetTT"), &_pLayerMan->_appConfig->_hoverTimer);
		ImGui::PopItemWidth();
		ImGui::PopStyleVar();
		ImGui::EndPopup();
	}
}

void LayerManager::LayerInfo::SyncAnims(bool sync)
{
	_sprites[SP_IDLE]->ClearSync();
	if (sync)
	{
		for (auto& sp : _sprites)
		{
			if (sp.first == SP_IDLE)
				continue;

			_sprites[SP_IDLE]->AddSync(sp.second.get());
		}
		_sprites[SP_IDLE]->Restart();
	}
}

void LayerManager::LayerInfo::OptimiseSprites(bool skipOptimised)
{
	sf::Vector2f idleToCenterOrig;
	sf::Vector2f idleToCenterNew;
	sf::Vector2<double> originalPivot(_pivot);
	sf::Vector2f idleOrigSize;
	sf::Vector2f idleNewSize;

	bool skipIdle = skipOptimised && (_sprites[SP_IDLE]->_optimised || _sprites[SP_IDLE]->_preCropSize != sf::Vector2f(0.f, 0.f));



	if (!skipIdle && _sprites[SP_IDLE]->FrameCount() == 1)
	{
		if(_pLayerMan->_storePreCropPivot && (_pLayerMan->GetLayer(_motionParent)!=nullptr))
			_preCropPivot = originalPivot;

		const CropInfo cropInfo = CropTextureTransparency(_sprites[SP_IDLE]->getTexture(), _sprites[SP_IDLE].path);

		idleToCenterOrig = 0.5f * sf::Vector2f(cropInfo.origSize);
		idleOrigSize = sf::Vector2f(cropInfo.origSize);

		auto orgPx = originalPivot * sf::Vector2<double>(cropInfo.origSize);
		auto& cropLocation = cropInfo.cropRect;
		const sf::Vector2<double> offset((double)cropLocation.left, (double)cropLocation.top);
		orgPx -= offset;
		_sprites[SP_IDLE]->UpdateSize();

		const auto newSize = cropLocation.getSize();

		const auto orgFrac = orgPx / sf::Vector2<double>(newSize);
		_pivot = orgFrac;

		const sf::Vector2f sizeShrinkAmt = sf::Vector2f(newSize) / sf::Vector2f(cropInfo.origSize);
		_motionStretchStrength = _motionStretchStrength * sizeShrinkAmt;

		idleToCenterNew = sf::Vector2f(offset) + 0.5f * sf::Vector2f(newSize);
		idleNewSize = sf::Vector2f(newSize);
	}
	else
	{
		idleToCenterOrig = idleToCenterNew = 0.5f * sf::Vector2f(_sprites[SP_IDLE]->Size());
	}

	for (int s = SP_TALK; s < SP_END; s++)
	{
		SpriteInfo& sp = _sprites[(SpriteType)s];

		if (sp.path == "")
			continue;

		bool skipThisSprite = skipOptimised && (sp->_optimised || sp->_preCropSize != sf::Vector2f(0.f, 0.f));

		if (skipThisSprite)
		{
			//reload it from the texman in case it was just optimised earlier in the list
			sp->ReloadTexture();
		}

		sf::Vector2f origSize;
		sf::Vector2f cropPosition;
		sf::Vector2f cropSize;

		if (!skipThisSprite && sp->FrameCount() == 1)
		{
			const CropInfo cropInfo = CropTextureTransparency(sp->getTexture(), sp.path);
			origSize = sf::Vector2f(cropInfo.origSize);
			cropPosition = sf::Vector2f(cropInfo.cropRect.getPosition());
			cropSize = sf::Vector2f(cropInfo.cropRect.getSize());
			sp->UpdateSize();
			sp->_preCropSize = origSize;
			sp->_cropOffset = cropPosition;
			sp->_optimised = true;

			if(cropInfo.reloadNeeded)
				sp->ReloadTexture(true, sp.path);
		}
		else
		{
			cropPosition = { 0.f,0.f };
			origSize = cropSize = sf::Vector2f(_sprites[SP_IDLE]->Size());
		}

		// assuming the centers of both sprites were aligned before the crop
		// - calculate the distance from this sprite's original top left to the idle sprite's original top left
		const sf::Vector2f activeToCenterOrig = 0.5f * origSize;
		const sf::Vector2f origCornerOffset = idleToCenterOrig - activeToCenterOrig;

		// - use the crop location and size to find the center of each new crop
		const sf::Vector2f activeToCenterNew = origCornerOffset + cropPosition + 0.5f * cropSize;

		// -calculate the distance between this center and the idle center to find the offset
		sp->_offsetFromIdle += idleToCenterNew - activeToCenterNew;
	}

}

LayerManager::CropInfo LayerManager::LayerInfo::CropTextureTransparency(sf::Texture* srcTex, std::string& imgpath)
{
	if (srcTex == nullptr)
		return CropInfo();

	auto found = _pLayerMan->_croppedImages.find(imgpath);
	if (found != _pLayerMan->_croppedImages.end())
	{
		logFmtToFile(_pLayerMan->_appConfig, "Already cropped %s...", imgpath.c_str());
		found->second.reloadNeeded = true;
		return found->second;
	}

	logFmtToFile(_pLayerMan->_appConfig, "Cropping %s...", imgpath.c_str());

	sf::Image croppedImg;
	CropInfo cropInfo;

	{
		sf::Image srcImg;
		srcImg.loadFromFile(imgpath);
		auto pxPtr = srcImg.getPixelsPtr();

		sf::Vector2u srcSize = srcImg.getSize();

		sf::Vector2u maxContent = { 0,0 };
		sf::Vector2u minContent = srcSize;
		int numpixels = srcSize.x * srcSize.y;

		for (unsigned int y = 0; y < srcSize.y; y++)
			for (unsigned int x = 0; x < srcSize.x; x++)
			{
				int fwdPix = (y * srcSize.x + x) * 4;
				if (pxPtr[fwdPix + 3] != 0)
				{
					maxContent.x = Max(x+1, maxContent.x);
					maxContent.y = Max(y+1, maxContent.y);

					minContent.x = Min(x, minContent.x);
					minContent.y = Min(y, minContent.y);
				}
			}

		minContent = Clamp(minContent, { 0,0 }, srcSize);
		maxContent = Clamp(maxContent, minContent, srcSize);

		sf::IntRect cropLocation(minContent.x, minContent.y, maxContent.x - minContent.x, maxContent.y - minContent.y);
		const auto cropSize = cropLocation.getSize();

		logFmtToFile(_pLayerMan->_appConfig, "Img Offset: %d, %d - new size: %d, %d", minContent.x, minContent.y, cropSize.x, cropSize.y);

		croppedImg.create(cropSize.x, cropSize.y, sf::Color(0, 0, 0, 0));
		croppedImg.copy(srcImg, 0, 0, cropLocation);
		cropInfo = { srcSize, cropLocation };

		//end scope to destroy the src image in case it's holding onto the file handle
	}

	// try removing it first, if we can't, then something's wrong
	std::error_code ec;
	std::filesystem::remove(imgpath, ec);
	if (ec)
	{
		logFmtToFile(_pLayerMan->_appConfig, "ERROR: Failed to remove %s - %s", imgpath.c_str(), ec.message().c_str());
	}

	if (croppedImg.saveToFile(imgpath))
	{
		_pLayerMan->_croppedImages[imgpath] = cropInfo;
		logFmtToFile(_pLayerMan->_appConfig, "Saved %s", imgpath.c_str());
	}
	else
	{
		logFmtToFile(_pLayerMan->_appConfig, "ERROR: Failed to save %s", imgpath.c_str());
	}


	// alpha premult on cropped image
	const auto imgSize = croppedImg.getSize();
	int channels = 4;
	const uint32_t pixelCount = imgSize.x * imgSize.y;

	int x = 0, y = 0;
	for (uint32_t i = 0u; i < pixelCount; i++)
	{
		auto pix = croppedImg.getPixel(x, y);
		if (pix.a > 0)
		{
			pix.r = (sf::Uint8)((float)pix.r * ((float)pix.a / 255));
			pix.g = (sf::Uint8)((float)pix.g * ((float)pix.a / 255));
			pix.b = (sf::Uint8)((float)pix.b * ((float)pix.a / 255));

			croppedImg.setPixel(x, y, pix);
		}
		else
			croppedImg.setPixel(x, y, sf::Color(0, 0, 0, 0));

		x++;
		if (x >= imgSize.x)
		{
			x = 0;
			y++;
		}

	}

	srcTex->loadFromImage(croppedImg);

	return cropInfo;
}

LayerManager::SpriteInfo LayerManager::SpriteInfo::Copy() const
{
	LayerManager::SpriteInfo copy;
	copy.importOpen = importOpen;
	copy.spriteOpen = spriteOpen;
	copy.oldSpriteOpen = oldSpriteOpen;
	copy.path = path;
	copy.tint = tint;
	copy.sprite = std::make_shared<SpriteSheet>(*sprite);

	return std::move(copy);
}
