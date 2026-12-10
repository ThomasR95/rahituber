#pragma once

// NOTE - FILE BROWSER IMPLEMENTATION LIFTED FROM
// https://codereview.stackexchange.com/questions/194553/c-dear-imgui-file-browser
// 

#include <vector>
#include <string>
#include <filesystem>

// With Visual Studio compiler, filesystem is still "experimental"
namespace fs = std::filesystem;

namespace imgui_ext {

  struct file {
    std::string alias;
    fs::path path;
    bool isDir = false;
  };

  class file_browser_modal final {

    //static const int modal_flags;

    std::string m_title;

    bool m_oldVisibility;

    int m_selection;

    fs::path m_currentPath;
    bool m_currentPathIsDir;

    fs::path m_chosenDir = "";

    std::vector<file> m_filesInScope;

    float m_width = 400;
    float m_height = 400;

    std::string m_savingName = "";
    bool* m_mergeFlag = nullptr;
    bool* m_portableFlag = nullptr;
    bool* m_optimiseFlag = nullptr;
    bool m_allowDirChange = true;

  public:

    file_browser_modal(const std::string& title, bool* mergingPtr = nullptr, bool* portableFlag = nullptr, bool* optimiseFlag = nullptr, bool allowDirChange = true);

    const bool render(const bool isVisible, std::string& outPath, bool saving = false, bool allowClear = true);

    fs::path GetLastChosenDir() { return m_chosenDir; }
    void SetStartingDir(fs::path _newDir) { m_chosenDir = _newDir; }

    std::vector<std::string> _acceptedExt = { ".png", ".bmp", ".jpg", ".jpeg" };

  };

};
