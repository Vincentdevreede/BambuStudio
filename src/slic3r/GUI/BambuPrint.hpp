#pragma once

// Printing through software of Bambu Lab. Printers and the network plugin can refuse print commands from an app that Bambu Lab
// did not sign, such as this one. So this app slices, and hands the sliced file to Bambu Connect or Bambu Studio, where the
// user chooses the printer and starts the print.

#include <vector>
#include <boost/algorithm/string.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#ifdef _WIN32
#include <wx/msw/registry.h>
#elif defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#endif

#include "libslic3r/AppConfig.hpp"
#include "BambuConnectLink.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MsgDialog.hpp"

namespace Slic3r { namespace GUI {

enum class BambuTool { Connect, Studio };

class BambuPrint
{
    static bool exists(const boost::filesystem::path& path)
    {
        boost::system::error_code error;
        return !path.empty() && boost::filesystem::exists(path, error);
    }

    // Another copy of this app is no help: it is not signed either.
    static bool is_this_app(const boost::filesystem::path& path)
    {
        const boost::filesystem::path own = into_path(wxStandardPaths::Get().GetExecutablePath());
        boost::system::error_code     error;
        if (boost::filesystem::equivalent(path, own, error) || boost::starts_with(own.string(), path.string() + "/"))
            return true;
#ifdef __APPLE__
        // The app of this version can have the same file name as the official one, but not the same identifier.
        bool              same = false;
        const std::string name = path.string();
        if (CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(name.data()), CFIndex(name.size()), true)) {
            if (CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, url)) {
                const CFStringRef id     = CFBundleGetIdentifier(bundle);
                const CFBundleRef main   = CFBundleGetMainBundle();
                const CFStringRef own_id = main ? CFBundleGetIdentifier(main) : nullptr;
                same = id && own_id && CFEqual(id, own_id);
                CFRelease(bundle);
            }
            CFRelease(url);
        }
        return same;
#else
        return false;
#endif
    }

    // Whether a program that the user chose can be Bambu Studio
    static bool usable(const boost::filesystem::path& path)
    {
        if (!exists(path) || is_this_app(path) || !boost::icontains(path.filename().string(), "bambu"))
            return false;
#if defined(_WIN32) || defined(__APPLE__)
        return true;
#else
        // A downloaded AppImage is not executable yet.
        return boost::filesystem::is_directory(path) || wxFileName::IsFileExecutable(from_path(path));
#endif
    }

#ifdef _WIN32
    static boost::filesystem::path registered(wxRegKey::StdKey root, const wxString& key)
    {
        wxLogNull       quiet;
        const wxRegKey  command(root, key + "\\shell\\open\\command");
        wxString        value;
        if (!command.Exists() || !command.QueryValue(wxEmptyString, value))
            return {};
        const boost::filesystem::path program = program_of_command(value.ToStdWstring());
        return exists(program) ? program : boost::filesystem::path();
    }
#endif

    static boost::filesystem::path studio()
    {
        const boost::filesystem::path chosen = into_path(from_u8(wxGetApp().app_config->get("bambu_studio_path")));
        if (usable(chosen))
            return chosen;
        std::vector<boost::filesystem::path> places;
#ifdef _WIN32
        // Not the user's own classes: this app can be registered there itself.
        places.push_back(registered(wxRegKey::HKLM, "SOFTWARE\\Classes\\bambustudio"));
        wxString programs;
        if (wxGetEnv("ProgramFiles", &programs))
            places.push_back(into_path(programs) / "Bambu Studio" / "bambu-studio.exe");
#elif defined(__APPLE__)
        places.push_back("/Applications/BambuStudio.app");
        places.push_back(into_path(wxGetHomeDir()) / "Applications" / "BambuStudio.app");
#else
        places.push_back("/var/lib/flatpak/app/com.bambulab.BambuStudio");
        places.push_back(into_path(wxGetHomeDir()) / ".local/share/flatpak/app/com.bambulab.BambuStudio");
#endif
        for (const auto& place : places)
            if (exists(place) && !is_this_app(place))
                return place;
        return {};
    }

    static bool start(const std::vector<wxString>& command)
    {
        std::vector<const wchar_t*> argv;
        for (const wxString& part : command)
            argv.push_back(part.wc_str());
        argv.push_back(nullptr);

        wxExecuteEnv environment;
        wxGetEnvMap(&environment.env);
#if !defined(_WIN32) && !defined(__APPLE__)
        // The start script of this app points these at its own libraries, which another program cannot use.
        for (const char* name : {"APPIMAGE", "APPDIR", "LD_LIBRARY_PATH", "LD_PRELOAD", "UNION_PRELOAD"})
            environment.env.erase(name);
#endif
        return ::wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER, nullptr, &environment) > 0;
    }

public:
    static wxString name(BambuTool tool) { return tool == BambuTool::Connect ? "Bambu Connect" : "Bambu Studio"; }

    // Bambu Lab has no Bambu Connect for Linux.
    static bool available(BambuTool tool)
    {
#if defined(_WIN32) || defined(__APPLE__)
        return true;
#else
        return tool == BambuTool::Studio;
#endif
    }

    static bool installed(BambuTool tool)
    {
        if (tool == BambuTool::Studio)
            return !studio().empty();
#ifdef _WIN32
        return !registered(wxRegKey::HKCR, "bambu-connect").empty();
#elif defined(__APPLE__)
        bool found = false;
        if (CFURLRef link = CFURLCreateWithString(kCFAllocatorDefault, CFSTR("bambu-connect://import-file"), nullptr)) {
            if (CFURLRef app = LSCopyDefaultApplicationURLForURL(link, kLSRolesAll, nullptr)) {
                found = true;
                CFRelease(app);
            }
            CFRelease(link);
        }
        return found;
#else
        return false;
#endif
    }

    static bool open(BambuTool tool, const boost::filesystem::path& file)
    {
        if (tool == BambuTool::Connect) {
            const wxString name = from_path(file.filename());
            return wxLaunchDefaultBrowser(from_u8(bambu_connect_link(into_u8(from_path(file)), into_u8(name))));
        }
        const boost::filesystem::path program = studio();
        if (program.empty())
            return false;
#ifdef __APPLE__
        return start({"/usr/bin/open", "-a", from_path(program), from_path(file)});
#else
        if (boost::filesystem::is_directory(program)) { // Flatpak, which only sees the files that are passed on like this
            wxPathList places;
            places.AddEnvList("PATH");
            const wxString flatpak = places.FindAbsoluteValidPath("flatpak");
            return !flatpak.empty() && start({flatpak, "run", "--file-forwarding", "com.bambulab.BambuStudio", "@@", from_path(file), "@@"});
        }
        return start({from_path(program), from_path(file)});
#endif
    }

    // Tells how to get the program. Returns whether it is there now.
    static bool offer(wxWindow* parent, BambuTool tool)
    {
        const bool    connect = tool == BambuTool::Connect;
        MessageDialog dialog(parent,
                             connect ? _L("Bambu Connect was not found. It is a small program by Bambu Lab that sends sliced files to your printer.") :
                                       _L("Bambu Studio was not found. Choose the program if it is installed in another place."),
                             name(tool), connect ? wxYES | wxCANCEL : wxYES | wxNO | wxCANCEL);
        dialog.SetButtonLabel(wxID_YES, _L("Open download page"));
        if (!connect)
            dialog.SetButtonLabel(wxID_NO, _L("Choose program"));
        const int answer = dialog.ShowModal();
        if (answer == wxID_YES)
            wxLaunchDefaultBrowser(connect ? "https://wiki.bambulab.com/en/software/bambu-connect" :
                                             "https://github.com/bambulab/BambuStudio/releases/latest");
        if (connect || answer != wxID_NO)
            return false;
        wxFileDialog files(parent, _L("Choose program"), "", "", wxFileSelectorDefaultWildcardStr, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (files.ShowModal() != wxID_OK)
            return false;
        if (!usable(into_path(files.GetPath()))) {
            show_error(parent, _L("This is not Bambu Studio, or the file is not allowed to run as a program."));
            return false;
        }
        wxGetApp().app_config->set("bambu_studio_path", into_u8(files.GetPath()));
        return true;
    }
};

}} // namespace Slic3r::GUI
