#pragma once
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <nlohmann/json.hpp>
#include <memory>

namespace Slic3r { namespace GUI {
// Provider lifecycle runs on the GUI thread. Providers cannot mutate the model.
class AssistantProvider {
public:
    using Json = nlohmann::json;
    virtual ~AssistantProvider() = default;
    virtual wxString name() const = 0;
    virtual bool start(const std::string &request) = 0;
    virtual bool busy() const = 0;
    virtual bool finished() const = 0;
    virtual Json response() = 0;
    virtual void cancel() = 0;
    static constexpr const char *contract = R"SCHEMA({"type":"object","properties":{"answer":{"type":"string"},"object_index":{"type":"integer"},"remove_parts":{"type":"array","items":{"type":"integer"}}},"required":["answer","object_index","remove_parts"],"additionalProperties":false})SCHEMA";
};

class CodexCliProvider final : public AssistantProvider {
    HANDLE child = nullptr;
    wxString prompt, schema, output;
public:
    ~CodexCliProvider() override { cancel(); }
    wxString name() const override { return "Codex"; }
    bool busy() const override { return child != nullptr; }
    bool finished() const override { return child && WaitForSingleObject(child,0)==WAIT_OBJECT_0; }
    Json response() override {
        DWORD code=1;
        if (!finished() || !GetExitCodeProcess(child,&code) || code!=0) { cancel(); return nullptr; }
        auto result=read_file(output);
        cancel();
        return Json::parse(std::string(result.ToUTF8()));
    }
    void cancel() override {
        if (child) {
            if (WaitForSingleObject(child,0)==WAIT_TIMEOUT) {
                TerminateProcess(child,1);
                WaitForSingleObject(child,1000);
            }
            CloseHandle(child);
            child = nullptr;
        }
        for (auto f : {prompt,schema,output}) if (!f.empty()) DeleteFileW(f.wc_str());
        prompt.clear(); schema.clear(); output.clear();
    }
    static bool write_temp(wxString &path, const std::string &bytes) {
        path = wxFileName::CreateTempFileName("bsc");
        wxFile file(path,wxFile::write);
        return file.IsOpened() && file.Write(bytes.data(),bytes.size())==bytes.size();
    }
    static wxString read_file(const wxString &path) {
        wxString value;
        if (!wxFileExists(path)) return value;
        wxFile file(path);
        if (file.IsOpened() && file.Length() < 262144) file.ReadAll(&value,wxConvUTF8);
        return value;
    }
    bool start(const std::string &request) override {
        wxString folder = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
        auto exe = read_file(folder + "\\codex-path.txt").Trim();
        if (!wxFileName(exe).IsAbsolute() || !wxFileExists(exe) || wxFileName(exe).GetFullName().Lower()!="codex.exe") return false;
        if (!write_temp(prompt,request) || !write_temp(schema,contract)) return false;
        output = wxFileName::CreateTempFileName("bsr");
        if (output.empty()) return false;
        std::wstring cmd = (wxString("\"")+exe+"\" exec --ignore-user-config --ignore-rules --ephemeral --skip-git-repo-check --sandbox read-only --disable shell_tool --output-schema \""+schema+"\" -o \""+output+"\" -").ToStdWstring();
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
        STARTUPINFOEXW startup{};
        auto &si=startup.StartupInfo;
        si.cb=sizeof(startup); si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdInput=CreateFileW(prompt.wc_str(),GENERIC_READ,FILE_SHARE_READ,&sa,OPEN_EXISTING,0,nullptr);
        si.hStdOutput=si.hStdError=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_WRITE|FILE_SHARE_READ,&sa,OPEN_EXISTING,0,nullptr);
        PROCESS_INFORMATION pi{};
        // Only pass the request and NUL, never unrelated handles owned by the slicer.
        HANDLE handles[]={si.hStdInput,si.hStdOutput};
        SIZE_T bytes=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<unsigned char> storage(bytes);
        startup.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        bool ok=false;
        if (bytes && InitializeProcThreadAttributeList(startup.lpAttributeList,1,0,&bytes)) {
            ok=si.hStdInput!=INVALID_HANDLE_VALUE && si.hStdOutput!=INVALID_HANDLE_VALUE &&
                UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr) &&
                CreateProcessW(exe.wc_str(),&cmd[0],nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,folder.wc_str(),&si,&pi);
            DeleteProcThreadAttributeList(startup.lpAttributeList);
        }
        for (auto handle:handles) if (handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (!ok) return false;
        CloseHandle(pi.hThread); child=pi.hProcess;
        return true;
    }

};
inline std::unique_ptr<AssistantProvider> make_assistant_provider() {
    return std::make_unique<CodexCliProvider>();
}
}}
