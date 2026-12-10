#include "file_browser_modal.h"

#include <limits>
#include <imgui.h>
#include "imgui-SFML.h"
#include "imgui_internal.h"

#ifdef _WIN32
    #include <Windows.h>
    #include <fileapi.h>
#else
    #define MAX_PATH 4095
    #include <mntent.h>
#endif

#include "defines.h"

#include "language.h"

using namespace imgui_ext;

#ifdef _WIN32
std::vector<std::wstring> GetVolumePaths(
  __in PWCHAR VolumeName
)
{
  DWORD  CharCount = MAX_PATH + 1;
  PWCHAR Names = NULL;
  PWCHAR NameIdx = NULL;
  BOOL   Success = FALSE;

  std::vector<std::wstring> outNames;

  for (;;)
  {
    //  Allocate a buffer to hold the paths.
    Names = (PWCHAR) new BYTE[CharCount * sizeof(WCHAR)];

    if (!Names)
    {
      //  If memory can't be allocated, return.
      return outNames;
    }

    //  Obtain all of the paths for this volume.
    Success = GetVolumePathNamesForVolumeNameW(
      VolumeName, Names, CharCount, &CharCount
    );

    if (Success)
    {
      break;
    }

    if (GetLastError() != ERROR_MORE_DATA)
    {
      DWORD Error = GetLastError();
      outNames.push_back(L"GetVolumePathNamesForVolumeNameW failed with error code " + std::to_wstring(Error));
      break;
    }

    //  Try again with the new suggested size.
    delete[] Names;
    Names = NULL;
  }

  if (Success)
  {
    //  output the various paths.
    for (NameIdx = Names;
      NameIdx[0] != L'\0';
      NameIdx += wcslen(NameIdx) + 1)
    {
      outNames.push_back(NameIdx);
      //wprintf(L"  %s", NameIdx);
    }
  }

  if (Names != NULL)
  {
    delete[] Names;
    Names = NULL;
  }

  return outNames;
}
#else
std::vector<std::wstring> GetVolumePaths(const wchar_t* VolumeName)
{
    std::vector<std::wstring> outNames;
    FILE* mountTable = setmntent("/etc/mtab", "r");
    if (mountTable == NULL)
    {
        outNames.push_back(L"Failed to open mount table");
        return outNames;
    }

    struct mntent* mountEntry;
    while ((mountEntry = getmntent(mountTable)) != NULL)
    {
        if (wcscmp(VolumeName, std::wstring(mountEntry->mnt_dir, mountEntry->mnt_dir + strlen(mountEntry->mnt_dir)).c_str()) == 0)
        {
            outNames.push_back(std::wstring(mountEntry->mnt_dir, mountEntry->mnt_dir + strlen(mountEntry->mnt_dir)));
        }
    }

    endmntent(mountTable);
    return outNames;
}
#endif

static void get_files_in_path(const fs::path& path, std::vector<file>& files, std::vector<std::string>& acceptedExt, bool allowDirChange = true) {
  files.clear();

  if (path.has_parent_path()) 
  {
    if (path.parent_path() == path)
    {

#ifdef _WIN32
      WCHAR  volumeName[MAX_PATH] = L"";
      WCHAR  deviceName[MAX_PATH] = L"";
      HANDLE handle = INVALID_HANDLE_VALUE;
      handle = FindFirstVolumeW(volumeName, ARRAYSIZE(volumeName));
      if (handle != INVALID_HANDLE_VALUE && handle != nullptr)
      {
        bool foundDrive = true;
        while (foundDrive)
        {
          size_t index = wcslen(volumeName) - 1;

          if (volumeName[0] != L'\\' ||
            volumeName[1] != L'\\' ||
            volumeName[2] != L'?' ||
            volumeName[3] != L'\\' ||
            volumeName[index] != L'\\')
          {
            // Bad path
            break;
          }

          //
          //  QueryDosDeviceW does not allow a trailing backslash,
          //  so temporarily remove it.
          volumeName[index] = L'\0';

          DWORD CharCount = QueryDosDeviceW(&volumeName[4], deviceName, ARRAYSIZE(deviceName));

          volumeName[index] = L'\\';

          auto paths = GetVolumePaths(volumeName);
          if (!paths.empty())
          {
            std::wstring driveNameString = paths[0];
            fs::path drive(driveNameString);
            bool valid = true;
            try {
              std::error_code ec;
              valid = fs::exists(drive, ec);
            }
            catch (fs::filesystem_error err) {
              valid = false;
            }
            
            if (valid && allowDirChange)
            {
              files.push_back({
              "[" + LangStr("files.SwitchTo") + drive.u8string() + "]",
              drive
                });
            }
            
          }
          foundDrive = FindNextVolumeW(handle, volumeName, ARRAYSIZE(volumeName));
        }
        FindVolumeClose(handle);
#else
        wchar_t volumeName[MAX_PATH] = L"";
        wchar_t deviceName[MAX_PATH] = L"";
        FILE* handle = setmntent("/etc/mtab", "r");

        if (handle != NULL)
        {
            bool foundDrive = true;
            struct mntent* mountEntry;
            while (foundDrive && (mountEntry = getmntent(handle)) != NULL)
            {
                std::string volumeStr = mountEntry->mnt_dir;
                std::mbstowcs(volumeName, volumeStr.c_str(), volumeStr.size() + 1);
                auto paths = GetVolumePaths(volumeName);

                if (!paths.empty())
                {
                    std::wstring driveNameString = paths[0];
                    fs::path drive(driveNameString);
                    bool valid = true;
                    try{
                        std::error_code ec;
                        valid = fs::exists(drive, ec);
                    } catch (fs::filesystem_error& err){
                        valid = false;
                    }

                    if (valid)
                    {
                        files.push_back({
                            "[" + LangStr("files.SwitchTo") + drive.u8string() + "]",
                            drive
                        });
                    }
                }
                foundDrive = (mountEntry != NULL);
            }
            endmntent(handle);

#endif
       
      }
    }
    else if(allowDirChange)
    {
      files.push_back({
        LangCStr("files.GoUp"),
        path.parent_path()
        });
    }
    
  }

  for (const fs::directory_entry& dirEntry : fs::directory_iterator(path)) {
    const fs::path& dirPath = dirEntry.path();

    if(fs::is_directory(dirPath))
      files.push_back({
          dirPath.filename().u8string() + "/",
          dirPath,
          true
        });
  }

  for (const fs::directory_entry& dirEntry2 : fs::directory_iterator(path)) {
    const fs::path& dirPath = dirEntry2.path();

    if (!fs::is_directory(dirPath))
    {
      std::string ext = dirPath.extension().u8string();
      for (char& c : ext)
        c = tolower(c);

      bool accepted = false;
      for (auto& str : acceptedExt)
        if (str == ext)
          accepted = true;

      if(accepted)
      files.push_back({
          " " + dirPath.filename().u8string(),
          dirPath,
          false
        });
    }
      
  }
}

static const int clamp_size_t_to_int(const size_t data) {
  static const int max_int = (std::numeric_limits<int>::max)();
  return static_cast<int>(data > max_int ? max_int : data);
}

static bool vector_file_items_getter(void* data, int idx, const char** out_text) {
  const std::vector<file>* v = reinterpret_cast<std::vector<file>*>(data);
  const int elementCount = clamp_size_t_to_int(v->size());
  if (idx < 0 || idx >= elementCount) return false;
  *out_text = v->at(idx).alias.data();
  return true;
}

static constexpr int modal_flags =
ImGuiWindowFlags_NoResize |
ImGuiWindowFlags_NoCollapse |
ImGuiWindowFlags_NoScrollbar;

file_browser_modal::file_browser_modal(const std::string& title, bool* mergingPtr, bool* portableFlag, bool* optimiseFlag, bool allowDirChange) :
  m_title(title),
  m_oldVisibility(false),
  m_selection(0),
  m_currentPath(fs::current_path()),
  m_currentPathIsDir(true),
  m_allowDirChange(allowDirChange){

  if (mergingPtr != nullptr)
    m_mergeFlag = mergingPtr;

  if (portableFlag != nullptr)
    m_portableFlag = portableFlag;

  if (optimiseFlag != nullptr)
    m_optimiseFlag = optimiseFlag;

}

// Will return true if file selected.
const bool file_browser_modal::render(const bool isVisible, std::string& outPath, bool saving, bool allowClear) {
  bool result = false;

  auto& style = ImGui::GetStyle();
  auto& io = ImGui::GetIO();
  float fontSize = ImGui::GetFont()->FontSize;
  float fontFrameHeight = style.FramePadding.y * 2.f + fontSize * 0.5f + style.ItemSpacing.y * 0.5f;
  float uiScale = io.FontGlobalScale * 2;

  if (m_oldVisibility != isVisible) {
    m_oldVisibility = isVisible;
    //Visiblity has changed.

    if (isVisible) {
      //Only run when the visibility state changes to visible.

      std::error_code ec;

      //Reset the path to the initial path.
      if (m_chosenDir.empty())
      {
        m_currentPath = fs::current_path(ec);
      }
      else
        m_currentPath = m_chosenDir;

      m_currentPathIsDir = fs::is_directory(m_currentPath, ec);

      m_savingName = "";

      fs::path initDirectory = m_currentPath;
      if (!m_currentPathIsDir)
      {
          m_savingName = m_currentPath.filename().replace_extension("").string();
          initDirectory = m_currentPath.parent_path();
      }

      if (initDirectory.empty() || initDirectory == "")
      {
        m_currentPath = fs::current_path(ec);
        m_currentPathIsDir = true;
      }

      

      //Update paths based on current path
      try {
        get_files_in_path(initDirectory, m_filesInScope, _acceptedExt, m_allowDirChange);
      }
      catch (...)
      {
#ifdef WIN32
        std::wstring msg = L"In file_browser_modal::render / start - Could not list the files in the current directory: ";
        msg = msg + initDirectory.wstring();
        msg = msg + L". Please report this bug :)";
        MessageBox(0, msg.c_str(), L"Error while listing files", MB_OK);
        return false;
#endif
      }

      ImVec2 wSize = ImGui::GetWindowSize();
      ImVec2 wPos = ImGui::GetWindowPos();

      m_width = 480;
      //m_height = 23 * fontFrameHeight;

      ImGui::SetNextWindowSize({ m_width * uiScale, -1 });
      ImGui::SetNextWindowPos({ wPos.x, wPos.y });

      //Make the modal visible.
      ImGui::OpenPopup(m_title.c_str());
    }
  }

  bool isOpen = true;
  if (ImGui::BeginPopupModal(m_title.c_str(), &isOpen, modal_flags)) {

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { ceil(4 * uiScale), ceil(2 * uiScale) });

    ImGui::SetWindowSize({ m_width * uiScale, -1 });

    std::error_code ec;

    std::string dir = m_currentPath.parent_path().u8string();
    if(fs::is_directory(m_currentPath, ec))
      dir = m_currentPath.u8string();

    ImGui::PushItemWidth(-1);

    if (m_allowDirChange)
    {
      ImGui::PushID("DirectoryBox");
      char dirBuf[MAX_PATH] = " ";
      ANSIToUTF8(dir).copy(dirBuf, MAX_PATH);
      if (ImGui::InputText("", dirBuf, MAX_PATH, ImGuiInputTextFlags_AutoSelectAll))
      {
        fs::path newPath(UTF8ToANSI(dirBuf));
        bool valid = false;
        std::error_code ec;
        try { valid = fs::exists(newPath, ec); }
        catch (fs::filesystem_error) { valid = false; }
        if (valid)
        {
          m_currentPath = newPath;
          m_currentPathIsDir = fs::is_directory(m_currentPath, ec);

          //If the selection is a directory, repopulate the list with the contents of that directory.
          if (m_currentPathIsDir) {
            try {
              get_files_in_path(m_currentPath, m_filesInScope, _acceptedExt, m_allowDirChange);
            }
            catch (...)
            {
#ifdef WIN32
              std::wstring msg = L"In file_browser_modal::render / BeginPopupModal - Could not list the files in the current directory: ";
              msg = msg + m_currentPath.wstring();
              msg = msg + L". Please report this bug :)";
              MessageBox(0, msg.c_str(), L"Error while listing files", MB_OK);
              return false;
#endif
            }
            m_selection = 0;
          }
        }
      }
      ImGui::PopID();
    }

    int sel = 0;
    for (file& filename : m_filesInScope)
    {
      if (filename.path == m_currentPath)
      {
        m_selection = sel;
        break;
      }
      sel++;
    }
    
    ImGui::PushID(m_currentPath.u8string().c_str());
    if (ImGui::ListBox("##", &m_selection, vector_file_items_getter, &m_filesInScope, (int)m_filesInScope.size(), 20)) {

      std::error_code ec;

      //Update current path to the selected list item.
      m_currentPath = m_filesInScope[m_selection].path;
      m_currentPathIsDir = fs::is_directory(m_currentPath, ec);

      //If the selection is a directory, repopulate the list with the contents of that directory.
      if (m_currentPathIsDir) 
      {
        try{
        get_files_in_path(m_currentPath, m_filesInScope, _acceptedExt, m_allowDirChange);
        }
        catch (...)
        {
#ifdef WIN32
          std::wstring msg = L"In file_browser_modal::render / ListBox - Could not list the files in the current directory: ";
          msg = msg + m_currentPath.wstring();
          msg = msg + L". Please report this bug :)";
          MessageBox(0, L"Error while listing files", msg.c_str(), MB_OK);
          return false;
#endif
        }
        m_selection = 0;

        m_currentPath.append(m_savingName);
        if (m_currentPath.has_extension() == false)
          m_currentPath = fs::path(m_currentPath.string() + ".xml");

        m_currentPathIsDir = fs::is_directory(m_currentPath, ec);

      }
      else
      {
        bool accepted = false;
        for (auto& str : _acceptedExt)
            if (str == m_currentPath.extension())
            {
                accepted = true;
                break;
            }

        if(accepted)
            m_savingName = m_currentPath.filename().replace_extension("").string();
      }
    }
    ImGui::PopID();
    ImGui::PopItemWidth();

    std::string filepath = "";

    std::string selectBtn = LangCStr("common.Confirm");
    if (saving)
    {
        if (!fs::is_directory(m_currentPath, ec))
            filepath = m_currentPath.string();
        else if (m_savingName != "")
            filepath = fs::path(m_currentPath).append(m_savingName).replace_extension(".xml").string();

      ImGui::TextWrapped(ANSIToUTF8(filepath).data());

      std::string editName = m_savingName;
      if (!fs::is_directory(m_currentPath, ec))
          editName = m_currentPath.filename().replace_extension("").string();

      char editBuf[MAX_PATH] = " ";
      ANSIToUTF8(editName).copy(editBuf, MAX_PATH);
      if (ImGui::InputText(LangCStr("files.LayerSetName"), editBuf, MAX_PATH, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_ElideLeft))
      {
        m_savingName = UTF8ToANSI(editBuf);
        if (!fs::is_directory(m_currentPath))
            m_currentPath.replace_filename(m_savingName);
        else
            m_currentPath.append(m_savingName);

        if (m_currentPath.has_extension() == false)
        {
          m_currentPath = fs::path(m_currentPath.string() + ".xml");
        }
        else if (m_currentPath.extension().string() != ".xml")
        {
          m_currentPath.replace_extension(".xml");
        }
        
        m_currentPathIsDir = fs::is_directory(m_currentPath, ec);
      }

      std::error_code ec;
      if (fs::exists(m_currentPath, ec))
        selectBtn = LangCStr("common.Overwrite");
      else
        selectBtn = LangCStr("common.Save");
    }
    else
    {
      float pathYPos = ImGui::GetCursorPosY();

      if (!fs::is_directory(m_currentPath, ec))
        filepath = m_currentPath.filename().u8string();

      if (m_allowDirChange)
      {
        ImGui::TextWrapped(filepath.data());
      }

      if (allowClear)
      {
        float clearBtnWidth = ImGui::CalcTextSize(LangCStr("files.ClearCurrent")).x + style.FramePadding.x * 2;
        ImGui::SetCursorPos({ ImGui::GetContentRegionAvail().x - (clearBtnWidth), pathYPos });

        if (LesserButton(LangCStr("files.ClearCurrent")))
        {
          m_currentPath = "";
          result = true;
        }
      }
    }

    float buttonsYPos = ImGui::GetCursorPosY();

    ImGui::Spacing();

    float selectBtnWidth = ImGui::CalcTextSize(selectBtn.c_str()).x + style.FramePadding.x * 2;
    float cancelBtnWidth = ImGui::CalcTextSize(LangCStr("common.Cancel")).x + style.FramePadding.x * 2;

    if (!saving && m_mergeFlag != nullptr)
    {
      ImGui::SetCursorPos({ ImGui::GetWindowContentRegionMin().x, buttonsYPos});
      bool mergeChecked = *m_mergeFlag;
      if (ImGui::Checkbox(LangCStr("files.MergeLayerSet"), &mergeChecked))
      {
        *m_mergeFlag = mergeChecked;
      }
    }

    ImGui::SetCursorPos({ ImGui::GetContentRegionAvail().x - (selectBtnWidth + cancelBtnWidth + style.ItemSpacing.x), buttonsYPos });

    if (LesserButton(LangCStr("common.Cancel")))
    {
      // clear flags to avoid retriggering these on next save
      if (m_portableFlag != nullptr)
        *m_portableFlag = false;

      if (m_optimiseFlag != nullptr)
        *m_optimiseFlag = false;

      ImGui::CloseCurrentPopup();
    }

    ImGui::SetCursorPos({ ImGui::GetContentRegionAvail().x - selectBtnWidth , buttonsYPos });

    // Make the "Select" button look / act disabled if the current selection is a directory.
    ImGui::BeginDisabled(m_currentPathIsDir);
    if (ImGui::Button(selectBtn.c_str())) {
      ImGui::CloseCurrentPopup();

      m_chosenDir = m_currentPath.parent_path();

      outPath = m_currentPath.string();
      result = true;
    }
    ImGui::EndDisabled();

    ImGui::PopStyleVar();

    ImGui::EndPopup();
  }

  return result;
}
