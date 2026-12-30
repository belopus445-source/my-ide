#include "arduino.h"
#include "boards.h"
#include "json.h"

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wininet.h>
#include <richedit.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using ArduinoCLI = arduino::Arduino;
using Path = std::filesystem::path;

const wchar_t* kMainClass = L"ESP32StudioMainWindow";
const wchar_t* kLibraryClass = L"ESP32StudioLibraryWindow";
const wchar_t* kSettingsClass = L"ESP32StudioSettingsWindow";
const wchar_t* kSerialClass = L"ESP32StudioSerialWindow";
const wchar_t* kWizardClass = L"ESP32StudioWizardWindow";
const wchar_t* kChoiceClass = L"ESP32StudioChoiceWindow";

const UINT WM_APP_LOG = WM_APP + 1;
const UINT WM_APP_ASYNC_DONE = WM_APP + 2;
const UINT WM_APP_CHOOSE = WM_APP + 3;
const UINT WM_APP_OPEN_WIZARD = WM_APP + 4;
const UINT WM_APP_SERIAL_DATA = WM_APP + 5;

enum ControlId {
    ID_BOARD_COMBO = 1001, ID_PORT_COMBO, ID_REFRESH_PORTS,
    ID_COMPILE = 1010, ID_UPLOAD, ID_COMPILE_UPLOAD, ID_NEW_SKETCH,
    ID_OPEN_FOLDER, ID_EXTERNAL_EDITOR, ID_CANCEL, ID_FILE_LIST,
    ID_EDITOR, ID_LOG, ID_COPY_LOG, ID_CLEAR_LOG, ID_SAVE_FILE,
    ID_LIBRARIES, ID_SETTINGS, ID_SERIAL, ID_WIZARD,
    ID_STATUS_LABEL = 1050, ID_ONLINE_LABEL,
    ID_LIBRARY_LIST = 1100, ID_LIBRARY_SEARCH, ID_LIBRARY_SEARCH_BUTTON,
    ID_LIBRARY_REFRESH, ID_LIBRARY_INSTALL, ID_LIBRARY_UNINSTALL, ID_LIBRARY_CLOSE,
    ID_SET_DATA = 1200, ID_SET_SKETCHBOOK, ID_SET_URLS, ID_SET_PROXY,
    ID_SET_AUTO, ID_SET_VERBOSE, ID_SET_HOURS, ID_SET_SAVE, ID_SET_CANCEL,
    ID_SET_CLEAR_CACHE, ID_SET_CACHE_LABEL, ID_SET_CHECK_UPDATES,
    ID_SERIAL_PORT = 1300, ID_SERIAL_BAUD, ID_SERIAL_OPEN, ID_SERIAL_SEND_EDIT,
    ID_SERIAL_SEND, ID_SERIAL_LOG, ID_SERIAL_CLEAR, ID_SERIAL_AUTO_SCROLL,
    ID_WIZARD_BOARD = 1400, ID_WIZARD_START, ID_WIZARD_CANCEL, ID_WIZARD_CLOSE,
    ID_WIZARD_PROGRESS, ID_WIZARD_STATUS, ID_WIZARD_LOG, ID_WIZARD_BASE_LIBS,
    ID_CHOICE_LIST = 1500, ID_CHOICE_OK, ID_CHOICE_CANCEL
};

const COLORREF kBackground = RGB(24, 27, 34);
const COLORREF kControl = RGB(35, 39, 48);
const COLORREF kText = RGB(230, 232, 240);
const COLORREF kMuted = RGB(160, 170, 185);
const COLORREF kAccent = RGB(0, 120, 215);
const COLORREF kError = RGB(255, 105, 105);

struct LogMessage {
    std::string text;
    bool error = false;
};
struct AsyncMessage {
    std::function<void()> done;
};
struct ChoiceRequest {
    std::vector<arduino::Candidate> candidates;
    HANDLE finished = nullptr;
    bool cancelled = true;
    arduino::Candidate selected;
};
struct SerialMessage {
    std::string text;
};

std::wstring widen(const std::string& value) { return ArduinoCLI::widen(value); }
std::string narrow(const std::wstring& value) { return ArduinoCLI::narrow(value); }

std::wstring environment(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (!needed) return {};
    std::wstring result(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, result.data(), needed);
    result.resize(written);
    return result;
}

Path local_app_data() {
    std::wstring value = environment(L"LOCALAPPDATA");
    if (!value.empty()) return Path(value);
    wchar_t buffer[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer))) return Path(buffer);
    return Path(environment(L"USERPROFILE")) / L"AppData" / L"Local";
}

Path module_directory(HINSTANCE instance) {
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        DWORD length = GetModuleFileNameW(instance, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (!length) return Path(environment(L"USERPROFILE"));
        if (length < buffer.size() - 1) return Path(std::wstring(buffer.data(), length)).parent_path();
        buffer.resize(buffer.size() * 2);
        if (buffer.size() > 32768) break;
    }
    return Path(environment(L"USERPROFILE"));
}

bool read_text(const Path& path, std::string& result) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    result.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (result.size() >= 3 && static_cast<unsigned char>(result[0]) == 0xef &&
        static_cast<unsigned char>(result[1]) == 0xbb && static_cast<unsigned char>(result[2]) == 0xbf)
        result.erase(0, 3);
    return true;
}

bool write_text(const Path& path, const std::string& value) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(value.data(), static_cast<std::streamsize>(value.size()));
    return static_cast<bool>(output);
}

std::string trim_copy(const std::string& value) {
    size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// Windows paths are case-insensitive. Return true when parent is the same as
// child or one of its ancestors; this is used to prevent destructive cache
// cleanup from reaching user sketches or the application directory.
bool path_is_prefix(const Path& parent, const Path& child) {
    auto p = parent.begin();
    auto c = child.begin();
    for (; p != parent.end(); ++p) {
        if (c == child.end()) return false;
        std::wstring left = p->wstring();
        std::wstring right = c->wstring();
        std::transform(left.begin(), left.end(), left.begin(), [](wchar_t value) {
            return static_cast<wchar_t>(towlower(value));
        });
        std::transform(right.begin(), right.end(), right.begin(), [](wchar_t value) {
            return static_cast<wchar_t>(towlower(value));
        });
        if (left != right) return false;
        ++c;
    }
    return true;
}

json::Value string_value(const std::string& value) {
    json::Value result;
    result.type = json::Type::String;
    result.string = value;
    return result;
}

json::Value bool_value(bool value) {
    json::Value result;
    result.type = json::Type::Bool;
    result.boolean = value;
    return result;
}

json::Value number_value(double value) {
    json::Value result;
    result.type = json::Type::Number;
    result.number = value;
    return result;
}

HWND make_label(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h = 22) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                           x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           nullptr, nullptr);
}

HWND make_button(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h = 30) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW,
                           x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           nullptr, nullptr);
}

HWND make_edit(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h = 25, bool multiline = false) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL;
    if (multiline) style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text, style, x, y, w, h, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
}

HWND make_combo(HWND parent, int id, int x, int y, int w, int h = 25, bool editable = true) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_VSCROLL | (editable ? CBS_DROPDOWN : CBS_DROPDOWNLIST);
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"COMBOBOX", L"", style, x, y, w, h, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
}

HWND make_list(HWND parent, int id, int x, int y, int w, int h) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_BORDER |
                           LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                           x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
}

HWND make_rich(HWND parent, int id, int x, int y, int w, int h, bool editor = false) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                  ES_WANTRETURN | (editor ? ES_AUTOHSCROLL : 0);
    HWND result = CreateWindowExW(WS_EX_CLIENTEDGE, L"RichEdit20W", L"", style, x, y, w, h, parent,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    if (result) {
        SendMessageW(result, EM_SETLIMITTEXT, editor ? 16 * 1024 * 1024 : 4 * 1024 * 1024, 0);
        SendMessageW(result, EM_SETTEXTMODE, TM_PLAINTEXT, 0);
        SendMessageW(result, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(kControl));
    }
    return result;
}

void rich_append(HWND control, const std::string& utf8, bool error = false, bool scroll = true) {
    if (!control || utf8.empty()) return;
    std::wstring text = widen(utf8);
    int length = GetWindowTextLengthW(control);
    SendMessageW(control, EM_SETSEL, length, length);
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    format.dwMask = CFM_COLOR | CFM_CHARSET;
    format.crTextColor = error ? kError : kText;
    format.bCharSet = DEFAULT_CHARSET;
    SendMessageW(control, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    SendMessageW(control, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
    if (scroll) SendMessageW(control, EM_SCROLLCARET, 0, 0);
}

void rich_set_text(HWND control, const std::string& utf8) {
    if (!control) return;
    std::wstring text = widen(utf8);
    SendMessageW(control, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

std::string rich_get_text(HWND control) {
    if (!control) return {};
    int length = GetWindowTextLengthW(control);
    std::wstring text(length + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(length);
    return narrow(text);
}

LRESULT color_message(HWND, UINT message, WPARAM wParam, LPARAM, HBRUSH background) {
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX) {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, kText);
        SetDCBrushColor(dc, kControl);
        return reinterpret_cast<LRESULT>(background);
    }
    return 0;
}

LRESULT draw_item(HWND, WPARAM, LPARAM lParam) {
    auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
    if (!item || item->CtlType != ODT_BUTTON) return FALSE;
    HDC dc = item->hDC;
    int id = static_cast<int>(item->CtlID);
    COLORREF color = kControl;
    if (id == ID_COMPILE || id == ID_COMPILE_UPLOAD || id == ID_WIZARD_START || id == ID_CHOICE_OK) color = kAccent;
    if (id == ID_CANCEL || id == ID_WIZARD_CANCEL) color = RGB(150, 55, 55);
    if (item->itemState & ODS_DISABLED) color = RGB(55, 58, 65);
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &item->rcItem, brush);
    DeleteObject(brush);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, (item->itemState & ODS_DISABLED) ? kMuted : kText);
    wchar_t text[512]{};
    GetWindowTextW(item->hwndItem, text, 512);
    DrawTextW(dc, text, -1, &item->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    return TRUE;
}

class App;
App* g_app = nullptr;

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();
    bool on_create();
    void shutdown();
    LRESULT on_main_command(WPARAM wParam, LPARAM lParam);
    void layout_main();
    void log(const std::string& text, bool error = false);
    void start_async(std::function<void()> work, std::function<void()> done);
    void cancel_operation();
    void update_buttons();
    bool choose_library(const std::vector<arduino::Candidate>& candidates, arduino::Candidate& selected);

    // Main window actions.
    void refresh_ports();
    void refresh_files();
    void load_selected_file();
    bool save_current_file();
    void new_sketch();
    void open_folder();
    void open_external_editor();
    void compile(bool upload_after);
    void upload_only();
    void copy_log();
    void clear_log();

    // Child windows.
    void open_library();
    void open_settings();
    void open_serial();
    void open_wizard();
    void create_library_controls(HWND window);
    void create_settings_controls(HWND window);
    void create_serial_controls(HWND window);
    void create_wizard_controls(HWND window);
    void library_refresh();
    void library_search();
    void library_install();
    void library_uninstall();
    void library_populate();
    void settings_save();
    void settings_clear_cache();
    void settings_check_updates();
    void reset_arduino();
    void serial_open_close();
    void serial_send();
    void serial_close();
    void wizard_start();
    void show_choice(ChoiceRequest* request);
    void choice_finish(bool accepted);

    // Child window procedures call these helpers.
    HWND library_window = nullptr, settings_window = nullptr, serial_window = nullptr;
    HWND wizard_window = nullptr, choice_window = nullptr;
    HWND library_list = nullptr, library_search_edit = nullptr;
    HWND serial_log = nullptr, serial_port_combo = nullptr, serial_baud_combo = nullptr;
    HWND serial_send_edit = nullptr, serial_open_button = nullptr;
    HWND wizard_board_combo = nullptr, wizard_progress = nullptr, wizard_status = nullptr;
    HWND wizard_log = nullptr, wizard_start_button = nullptr, wizard_base_libs = nullptr;
    HWND choice_list = nullptr;
    ChoiceRequest* choice_request = nullptr;

    HINSTANCE instance = nullptr;
    HWND main_window = nullptr;
    Path application_directory, root_directory, settings_file, log_file;
    arduino::Settings settings;
    std::unique_ptr<ArduinoCLI> arduino;
    HFONT font_ui = nullptr, font_mono = nullptr;
    HBRUSH background_brush = nullptr, control_brush = nullptr;
    HANDLE cancel_event = nullptr;
    bool busy = false;

    HWND board_combo = nullptr, port_combo = nullptr, file_list = nullptr, editor = nullptr, log_control = nullptr;
    HWND status_label = nullptr, online_label = nullptr;
    Path current_sketch, current_file;
    std::vector<Path> sketch_files;
    std::mutex log_mutex;
    std::string log_text;

    std::vector<arduino::Library> installed_cache;
    std::vector<arduino::Candidate> search_cache;
    std::string library_error;
    int library_mode = 0; // 0 installed, 1 search results

    HANDLE serial_handle = nullptr, serial_thread = nullptr;
    std::atomic<bool> serial_stop{false};
    std::wstring serial_port;
    int serial_baud = 115200;

    bool wizard_succeeded = false;
    unsigned long long next_update_check = 0;

    std::wstring selected_fqbn() const;
    std::wstring selected_port() const;
    bool confirm_install(const std::wstring& fqbn);
    void refresh_cache_size();
    unsigned long long directory_size(const Path& path) const;
    void append_serial_data(const std::string& text);
    void set_wizard_status(const std::string& text);
};

LRESULT CALLBACK main_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK library_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK settings_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK serial_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK wizard_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK choice_proc(HWND, UINT, WPARAM, LPARAM);

bool register_class(HINSTANCE instance, const wchar_t* name, WNDPROC proc) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = g_app ? g_app->background_brush : static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    wc.lpszClassName = name;
    return RegisterClassExW(&wc) != 0;
}

App::App(HINSTANCE instance_value) : instance(instance_value) {
    cancel_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    background_brush = CreateSolidBrush(kBackground);
    control_brush = CreateSolidBrush(kControl);
    font_ui = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    font_mono = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    LoadLibraryW(L"RICHED20.DLL");
}

App::~App() {
    shutdown();
}

bool App::on_create() {
    application_directory = module_directory(instance);
    root_directory = local_app_data() / L"ESP32Studio";
    settings_file = root_directory / L"settings.json";
    log_file = root_directory / L"Logs" / L"esp32studio.log";
    settings.data_dir = application_directory / L"arduino15";
    settings.sketchbook_dir = root_directory / L"sketchbook";
    settings.additional_urls = widen(arduino::kEsp32Index);
    std::error_code initial_directory_error;
    std::filesystem::create_directories(log_file.parent_path(), initial_directory_error);

    std::string settings_text;
    if (read_text(settings_file, settings_text)) {
        json::Value root;
        std::string error;
        if (json::parse(settings_text, root, &error) && root.type == json::Type::Object) {
            if (const auto* value = root.get("dataDir"); value && value->type == json::Type::String)
                settings.data_dir = widen(value->string);
            if (const auto* value = root.get("sketchbookDir"); value && value->type == json::Type::String)
                settings.sketchbook_dir = widen(value->string);
            if (const auto* value = root.get("additionalUrls"); value && value->type == json::Type::String)
                settings.additional_urls = widen(value->string);
            if (const auto* value = root.get("proxy"); value && value->type == json::Type::String)
                settings.proxy = widen(value->string);
            if (const auto* value = root.get("autoInstallLibraries"); value)
                settings.auto_install_libraries = value->as_bool(settings.auto_install_libraries);
            if (const auto* value = root.get("verbose"); value)
                settings.verbose = value->as_bool(settings.verbose);
            if (const auto* value = root.get("updateCheckHours"); value)
                settings.update_check_hours = static_cast<int>(value->as_number(settings.update_check_hours));
        } else {
            log("Настройки не прочитаны; используются значения по умолчанию. " + error, true);
        }
    }

    // Settings written by earlier versions used the per-user arduino15 path.
    // Move only that known default to the program directory; custom paths are
    // preserved. The old cache is not deleted during this change.
    const Path legacy_data_dir = root_directory / L"arduino15";
    const Path program_data_dir = application_directory / L"arduino15";
    if (settings.data_dir == legacy_data_dir && program_data_dir != legacy_data_dir) {
        settings.data_dir = program_data_dir;
        log("Рабочие каталоги CLI перенесены в папку программы: " + narrow(program_data_dir.wstring()));
    }
    if (settings.data_dir.empty()) settings.data_dir = program_data_dir;
    if (settings.sketchbook_dir.empty()) settings.sketchbook_dir = root_directory / L"sketchbook";
    std::error_code ec;
    std::filesystem::create_directories(root_directory, ec);
    std::filesystem::create_directories(Path(settings.data_dir), ec);
    std::filesystem::create_directories(Path(settings.sketchbook_dir), ec);
    std::filesystem::create_directories(log_file.parent_path(), ec);

    arduino = std::make_unique<ArduinoCLI>(application_directory, settings,
        [this](const std::string& text, bool error) { log(text, error); },
        [this] { return WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0; },
        [this](const std::vector<arduino::Candidate>& candidates, arduino::Candidate& selected) {
            return choose_library(candidates, selected);
        });
    std::string config_error;
    if (!arduino->write_config(&config_error)) log(config_error, true);

    // Create controls after the model has been initialized.
    make_label(main_window, 0, L"ESP32 Studio — только ESP32", 15, 10, 400);
    make_label(main_window, 0, L"Плата", 15, 38, 100);
    board_combo = make_combo(main_window, ID_BOARD_COMBO, 15, 58, 330, 25, false);
    make_label(main_window, 0, L"COM-порт", 360, 38, 150);
    port_combo = make_combo(main_window, ID_PORT_COMBO, 360, 58, 180);
    make_button(main_window, ID_REFRESH_PORTS, L"Обновить порты", 550, 58, 120);
    online_label = make_label(main_window, ID_ONLINE_LABEL, L"Сеть: проверка...", 690, 62, 300);
    status_label = make_label(main_window, ID_STATUS_LABEL, L"Готов", 15, 125, 500);

    make_button(main_window, ID_COMPILE, L"Скомпилировать", 15, 88, 135);
    make_button(main_window, ID_UPLOAD, L"Загрузить", 160, 88, 110);
    make_button(main_window, ID_COMPILE_UPLOAD, L"Компилировать и загрузить", 280, 88, 195);
    make_button(main_window, ID_NEW_SKETCH, L"Новый скетч", 485, 88, 135);
    make_button(main_window, ID_OPEN_FOLDER, L"Открыть папку", 630, 88, 135);
    make_button(main_window, ID_EXTERNAL_EDITOR, L"Внешний редактор", 775, 88, 155);
    make_button(main_window, ID_CANCEL, L"Отмена", 1110, 88, 105);

    make_label(main_window, 0, L"Файлы скетча", 15, 145, 205);
    file_list = make_list(main_window, ID_FILE_LIST, 15, 165, 205, 270);
    make_label(main_window, 0, L"Код (сохранение: Ctrl+S / кнопка ниже)", 235, 145, 500);
    editor = make_rich(main_window, ID_EDITOR, 235, 165, 1000, 270, true);
    make_label(main_window, 0, L"Журнал arduino-cli (stdout / stderr)", 15, 445, 500);
    log_control = make_rich(main_window, ID_LOG, 15, 465, 1230, 280);

    make_button(main_window, ID_SAVE_FILE, L"Сохранить", 15, 805, 105);
    make_button(main_window, ID_COPY_LOG, L"Копировать лог", 130, 805, 135);
    make_button(main_window, ID_CLEAR_LOG, L"Очистить лог", 275, 805, 120);
    make_button(main_window, ID_LIBRARIES, L"Библиотеки", 760, 805, 115);
    make_button(main_window, ID_SETTINGS, L"Настройки", 885, 805, 110);
    make_button(main_window, ID_SERIAL, L"Порт / монитор", 1005, 805, 135);
    make_button(main_window, ID_WIZARD, L"Мастер", 1150, 805, 90);
    layout_main();

    for (const auto& board : boards::curated()) {
        std::wstring name = widen(board.name_ru) + L"  [" + widen(board.fqbn) + L"]";
        SendMessageW(board_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
    }
    SendMessageW(board_combo, CB_SETCURSEL, 0, 0);
    refresh_ports();

    EnumChildWindows(main_window, [](HWND child, LPARAM) -> BOOL {
        int id = static_cast<int>(GetWindowLongPtrW(child, GWLP_ID));
        HFONT font = (id == ID_EDITOR || id == ID_LOG) ? g_app->font_mono : g_app->font_ui;
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return TRUE;
    }, 0);

    current_sketch = Path(settings.sketchbook_dir) / L"Blink";
    if (!std::filesystem::exists(current_sketch)) new_sketch();
    else {
        refresh_files();
        if (!sketch_files.empty()) {
            current_file = sketch_files.front();
            std::string text;
            if (read_text(current_file, text)) rich_set_text(editor, text);
        }
    }
    refresh_cache_size();
    DWORD network_flags = 0;
    bool online = InternetGetConnectedState(&network_flags, 0) != FALSE;
    SetWindowTextW(online_label, online ? L"Сеть: доступна · загрузки только по действиям" : L"Сеть: offline · загрузка недоступна");
    if (settings.update_check_hours > 0)
        next_update_check = GetTickCount64() + static_cast<unsigned long long>(settings.update_check_hours) * 3600000ULL;
    else next_update_check = 0;
    SetTimer(main_window, 1, 5000, nullptr);
    log("ESP32 Studio запущен. Arduino IDE не требуется.");
    log("По умолчанию устанавливается только esp32:esp32; другие ядра не будут загружены.");
    if (!std::filesystem::exists(Path(settings.data_dir) / L"packages" / L"esp32" / L"hardware" / L"esp32"))
        PostMessageW(main_window, WM_APP_OPEN_WIZARD, 0, 0);
    return true;
}

void App::shutdown() {
    if (serial_handle || serial_thread) serial_close();
    if (choice_request) choice_finish(false);
    HWND windows[] = {library_window, settings_window, serial_window, wizard_window, choice_window};
    for (HWND window : windows) if (window && IsWindow(window)) DestroyWindow(window);
    library_window = settings_window = serial_window = wizard_window = choice_window = nullptr;
    if (main_window && IsWindow(main_window)) KillTimer(main_window, 1);
    if (cancel_event) { CloseHandle(cancel_event); cancel_event = nullptr; }
    if (font_ui) { DeleteObject(font_ui); font_ui = nullptr; }
    if (font_mono) { DeleteObject(font_mono); font_mono = nullptr; }
    if (background_brush) { DeleteObject(background_brush); background_brush = nullptr; }
    if (control_brush) { DeleteObject(control_brush); control_brush = nullptr; }
}

std::wstring App::selected_fqbn() const {
    if (!board_combo) return L"esp32:esp32:esp32";
    int length = GetWindowTextLengthW(board_combo);
    std::wstring value(length + 1, L'\0');
    GetWindowTextW(board_combo, value.data(), length + 1);
    value.resize(length);
    // The combo item contains a Russian description and [FQBN]. Use the
    // curated list by index when possible, so the actual CLI argument is exact.
    LRESULT selection = SendMessageW(board_combo, CB_GETCURSEL, 0, 0);
    if (selection >= 0 && static_cast<size_t>(selection) < boards::curated().size())
        return widen(boards::curated()[selection].fqbn);
    size_t open = value.rfind(L'['), close = value.rfind(L']');
    if (open != std::wstring::npos && close != std::wstring::npos && close > open)
        return value.substr(open + 1, close - open - 1);
    return value;
}

std::wstring App::selected_port() const {
    if (!port_combo) return {};
    int length = GetWindowTextLengthW(port_combo);
    std::wstring value(length + 1, L'\0');
    GetWindowTextW(port_combo, value.data(), length + 1);
    value.resize(length);
    return value;
}

void App::refresh_ports() {
    if (!port_combo) return;
    std::wstring previous = selected_port();
    std::set<std::wstring> unique;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (DWORD index = 0;; ++index) {
            wchar_t name[512]{}, data[512]{};
            DWORD name_size = sizeof(name) / sizeof(name[0]);
            DWORD data_size = sizeof(data);
            DWORD type = 0;
            LONG status = RegEnumValueW(key, index, name, &name_size, nullptr, &type,
                                        reinterpret_cast<LPBYTE>(data), &data_size);
            if (status == ERROR_NO_MORE_ITEMS) break;
            if (status != ERROR_SUCCESS) continue;
            size_t characters = data_size / sizeof(wchar_t);
            if (characters >= 512) characters = 511;
            data[characters] = L'\0';
            std::wstring port(data);
            if (!port.empty()) unique.insert(port);
        }
        RegCloseKey(key);
    }
    // Re-enumerate into a vector to keep the combo stable and sorted.
    std::vector<std::wstring> ports(unique.begin(), unique.end());
    if (!previous.empty() && unique.count(previous) == 0) ports.push_back(previous);
    std::sort(ports.begin(), ports.end());
    SendMessageW(port_combo, CB_RESETCONTENT, 0, 0);
    for (const auto& port : ports) SendMessageW(port_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(port.c_str()));
    if (!previous.empty()) {
        LRESULT found = SendMessageW(port_combo, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(previous.c_str()));
        if (found >= 0) SendMessageW(port_combo, CB_SETCURSEL, found, 0);
        else SetWindowTextW(port_combo, previous.c_str());
    } else if (!ports.empty()) SendMessageW(port_combo, CB_SETCURSEL, 0, 0);
    if (!busy && status_label)
        SetWindowTextW(status_label, (L"Порт: " + (selected_port().empty() ? L"не выбран" : selected_port())).c_str());
}

void App::layout_main() {
    if (!main_window) return;
    RECT rect{};
    GetClientRect(main_window, &rect);
    int width = rect.right, height = rect.bottom;
    if (width < 1000) width = 1000;
    if (height < 700) height = 700;
    auto move = [this](int id, int x, int y, int w, int h) {
        HWND control = GetDlgItem(main_window, id);
        if (control) MoveWindow(control, x, y, w, h, TRUE);
    };
    move(ID_CANCEL, width - 120, 88, 105, 30);
    move(ID_FILE_LIST, 15, 165, 205, std::max(150, height - 580));
    move(ID_EDITOR, 235, 165, width - 250, std::max(150, height - 580));
    move(ID_LOG, 15, 465, width - 30, std::max(100, height - 570));
    int bottom = height - 45;
    move(ID_SAVE_FILE, 15, bottom, 105, 30);
    move(ID_COPY_LOG, 130, bottom, 135, 30);
    move(ID_CLEAR_LOG, 275, bottom, 120, 30);
    move(ID_LIBRARIES, width - 520, bottom, 115, 30);
    move(ID_SETTINGS, width - 395, bottom, 110, 30);
    move(ID_SERIAL, width - 275, bottom, 135, 30);
    move(ID_WIZARD, width - 130, bottom, 115, 30);
}

void App::log(const std::string& text, bool error) {
    if (text.empty()) return;
    {
        std::lock_guard<std::mutex> lock(log_mutex);
        log_text += text;
        if (log_text.size() > 4 * 1024 * 1024) log_text.erase(0, log_text.size() - 4 * 1024 * 1024);
        std::ofstream output(log_file, std::ios::binary | std::ios::app);
        if (output) output << text;
    }
    auto* message = new LogMessage{text, error};
    if (!PostMessageW(main_window, WM_APP_LOG, reinterpret_cast<WPARAM>(message), 0)) delete message;
}

void App::start_async(std::function<void()> work, std::function<void()> done) {
    if (busy) {
        log("Другая операция уже выполняется.", true);
        return;
    }
    busy = true;
    ResetEvent(cancel_event);
    update_buttons();
    std::thread([this, work = std::move(work), done = std::move(done)]() mutable {
        try { work(); }
        catch (const std::exception& exception) { log(std::string("Внутренняя ошибка: ") + exception.what(), true); }
        catch (...) { log("Внутренняя ошибка операции.", true); }
        auto* message = new AsyncMessage{std::move(done)};
        if (!PostMessageW(main_window, WM_APP_ASYNC_DONE, reinterpret_cast<WPARAM>(message), 0)) delete message;
    }).detach();
}

void App::cancel_operation() {
    // The worker waits only for ChoiceRequest::finished. Set the operation
    // cancellation flag first, then let the GUI thread finish the choice and
    // signal that event; the worker must never free a request still owned by
    // a posted WM_APP_CHOOSE message or an open choice window.
    if (cancel_event && (busy || choice_request)) SetEvent(cancel_event);
    if (choice_request) {
        choice_finish(false);
        log("Выбор библиотеки отменён.");
        return;
    }
    log("Запрос на отмену операции.");
}

void App::update_buttons() {
    int ids[] = {ID_COMPILE, ID_UPLOAD, ID_COMPILE_UPLOAD, ID_NEW_SKETCH, ID_OPEN_FOLDER,
                 ID_EXTERNAL_EDITOR, ID_LIBRARIES, ID_SETTINGS, ID_SERIAL, ID_WIZARD};
    for (int id : ids) {
        HWND control = GetDlgItem(main_window, id);
        if (control) EnableWindow(control, busy ? FALSE : TRUE);
    }
    HWND cancel = GetDlgItem(main_window, ID_CANCEL);
    if (cancel) EnableWindow(cancel, busy ? TRUE : FALSE);
    if (status_label) SetWindowTextW(status_label, busy ? L"Выполняется операция · можно отменить" : L"Готов");
}

unsigned long long App::directory_size(const Path& path) const {
    unsigned long long total = 0;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return 0;
    std::filesystem::recursive_directory_iterator it(path, std::filesystem::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec)) {
            auto size = it->file_size(ec);
            if (!ec) total += size;
            ec.clear();
        }
    }
    return total;
}

void App::refresh_cache_size() {
    // CLI libraries now live below data_dir/user/libraries. Sketches in
    // sketchbook_dir are user data and are not included in the CLI cache size.
    unsigned long long bytes = directory_size(Path(settings.data_dir));
    double mib = static_cast<double>(bytes) / (1024.0 * 1024.0);
    std::wstring text = L"Кэш: " + std::to_wstring(static_cast<unsigned long long>(mib)) + L" MiB";
    if (settings_window) {
        HWND label = GetDlgItem(settings_window, ID_SET_CACHE_LABEL);
        if (label) SetWindowTextW(label, text.c_str());
    }
}

void App::refresh_files() {
    sketch_files.clear();
    if (file_list) SendMessageW(file_list, LB_RESETCONTENT, 0, 0);
    if (current_sketch.empty()) return;
    std::error_code ec;
    if (!std::filesystem::is_directory(current_sketch, ec)) return;
    std::filesystem::recursive_directory_iterator it(current_sketch, std::filesystem::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_directory(ec)) {
            auto name = it->path().filename().wstring();
            if (name == L".git" || name == L".esp32studio-build" || name == L"build" || name == L".pio")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        auto extension = it->path().extension().wstring();
        std::wstring lower_extension;
        for (wchar_t c : extension) lower_extension.push_back(static_cast<wchar_t>(towlower(c)));
        if (lower_extension == L".ino" || lower_extension == L".h" || lower_extension == L".hpp" ||
            lower_extension == L".cpp" || lower_extension == L".c" || lower_extension == L".cc")
            sketch_files.push_back(it->path());
    }
    std::sort(sketch_files.begin(), sketch_files.end());
    for (const auto& file : sketch_files) {
        Path relative = file.lexically_relative(current_sketch);
        SendMessageW(file_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(relative.c_str()));
    }
}

void App::load_selected_file() {
    if (!file_list) return;
    LRESULT selection = SendMessageW(file_list, LB_GETCURSEL, 0, 0);
    if (selection == LB_ERR || static_cast<size_t>(selection) >= sketch_files.size()) return;
    if (current_file == sketch_files[selection]) return;
    if (!current_file.empty()) {
        int choice = MessageBoxW(main_window, L"Сохранить изменения в предыдущем файле?", L"ESP32 Studio",
                                 MB_YESNOCANCEL | MB_ICONQUESTION);
        if (choice == IDCANCEL) {
            for (size_t i = 0; i < sketch_files.size(); ++i) {
                if (sketch_files[i] == current_file) {
                    SendMessageW(file_list, LB_SETCURSEL, static_cast<WPARAM>(i), 0);
                    break;
                }
            }
            return;
        }
        if (choice == IDYES && !save_current_file()) return;
    }
    current_file = sketch_files[selection];
    std::string text;
    if (read_text(current_file, text)) rich_set_text(editor, text);
    else log("Не удалось прочитать файл: " + narrow(current_file.wstring()), true);
    SetWindowTextW(status_label, (L"Файл: " + current_file.filename().wstring()).c_str());
}

bool App::save_current_file() {
    if (current_file.empty() || !editor) return false;
    std::string text = rich_get_text(editor);
    if (!write_text(current_file, text)) {
        log("Не удалось сохранить файл: " + narrow(current_file.wstring()), true);
        return false;
    }
    log("Сохранён: " + narrow(current_file.wstring()));
    return true;
}

void App::new_sketch() {
    Path base(settings.sketchbook_dir);
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    Path folder = base / L"Blink";
    for (int suffix = 2; std::filesystem::exists(folder, ec); ++suffix)
        folder = base / (L"Blink" + std::to_wstring(suffix));
    std::filesystem::create_directories(folder, ec);
    Path ino = folder / L"Blink.ino";
    std::string contents =
        "#include <Arduino.h>\n\n"
        "// ESP32 Studio: Blink for " + narrow(selected_fqbn()) + "\n"
        "void setup() {\n"
        "  pinMode(LED_BUILTIN, OUTPUT);\n"
        "  Serial.begin(115200);\n"
        "}\n\n"
        "void loop() {\n"
        "  digitalWrite(LED_BUILTIN, HIGH);\n"
        "  delay(500);\n"
        "  digitalWrite(LED_BUILTIN, LOW);\n"
        "  delay(500);\n"
        "}\n";
    if (!write_text(ino, contents)) {
        log("Не удалось создать скетч Blink.", true);
        return;
    }
    current_sketch = folder;
    current_file = ino;
    refresh_files();
    for (size_t i = 0; i < sketch_files.size(); ++i) {
        if (sketch_files[i] == ino) SendMessageW(file_list, LB_SETCURSEL, static_cast<WPARAM>(i), 0);
    }
    rich_set_text(editor, contents);
    log("Создан новый скетч Blink: " + narrow(folder.wstring()));
}

void App::open_folder() {
    Path folder = current_sketch.empty() ? Path(settings.sketchbook_dir) : current_sketch;
    HINSTANCE result = ShellExecuteW(main_window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) log("Не удалось открыть папку скетча.", true);
}

void App::open_external_editor() {
    if (current_file.empty()) {
        log("Сначала выберите файл скетча.", true);
        return;
    }
    std::wstring parameters = process::quote_argument(current_file.wstring());
    HINSTANCE result = ShellExecuteW(main_window, L"open", L"notepad.exe", parameters.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) log("Не удалось открыть внешний редактор (Notepad).", true);
}

bool App::confirm_install(const std::wstring& fqbn) {
    bool core_needed = false, builtin_needed = false;
    unsigned long long download_bytes = 0;
    std::string plan_error;
    if (!arduino->install_plan(fqbn, core_needed, builtin_needed, download_bytes, &plan_error)) {
        log("Не удалось рассчитать состав установки: " + plan_error, true);
        return false;
    }
    if (!core_needed && !builtin_needed) return true;
    const double mib = static_cast<double>(download_bytes) / (1024.0 * 1024.0);
    std::wostringstream message;
    message << L"Перед установкой:\n";
    if (core_needed) message << L"• только esp32:esp32 и toolchain выбранной платы\n";
    if (builtin_needed) message << L"• discovery tools для Arduino CLI\n";
    message << L"• примерный объём архивов: " << std::fixed << std::setprecision(1) << mib
            << L" MiB\nУже кэшированные архивы повторно не скачиваются.\n"
            << L"Другие ядра не будут установлены. Продолжить?";
    HWND parent = wizard_window && IsWindow(wizard_window) ? wizard_window : main_window;
    return MessageBoxW(parent, message.str().c_str(), L"Подтверждение установки",
                       MB_YESNO | MB_ICONQUESTION) == IDYES;
}

void App::compile(bool upload_after) {
    if (current_sketch.empty()) new_sketch();
    if (current_sketch.empty()) return;
    // The compiler reads files from disk, not from the RichEdit buffer.
    // Save before starting so an edit cannot be silently omitted from Blink.
    if (!current_file.empty() && !save_current_file()) return;
    Path sketch = current_sketch;
    std::wstring fqbn = selected_fqbn();
    std::wstring port = selected_port();
    if (!confirm_install(fqbn)) return;
    start_async([this, sketch, fqbn, upload_after, port] {
        auto result = arduino->compile(sketch, fqbn);
        if (upload_after && result.started && result.exit_code == 0 && !result.cancelled && !result.timed_out)
            arduino->upload(sketch, fqbn, port);
    }, [this] { refresh_cache_size(); });
}

void App::upload_only() {
    if (current_sketch.empty()) {
        log("Сначала создайте или откройте скетч.", true);
        return;
    }
    std::wstring port = selected_port();
    if (port.empty()) {
        log("Выберите COM-порт ESP32.", true);
        return;
    }
    if (!std::filesystem::exists(arduino->build_directory(current_sketch))) {
        log("Сначала скомпилируйте скетч: binaries ещё не созданы.", true);
        return;
    }
    Path sketch = current_sketch;
    std::wstring fqbn = selected_fqbn();
    if (!confirm_install(fqbn)) return;
    start_async([this, sketch, fqbn, port] { arduino->upload(sketch, fqbn, port); }, {});
}

void App::copy_log() {
    if (!log_control) return;
    SendMessageW(log_control, EM_SETSEL, 0, -1);
    SendMessageW(log_control, WM_COPY, 0, 0);
    SendMessageW(log_control, EM_SETSEL, -1, 0);
}

void App::clear_log() {
    {
        std::lock_guard<std::mutex> lock(log_mutex);
        log_text.clear();
    }
    if (log_control) SetWindowTextW(log_control, L"");
    std::ofstream output(log_file, std::ios::binary | std::ios::trunc);
}

bool App::choose_library(const std::vector<arduino::Candidate>& candidates, arduino::Candidate& selected) {
    if (!cancel_event || WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0) return false;
    auto* request = new ChoiceRequest;
    request->candidates = candidates;
    request->finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!request->finished) { delete request; return false; }
    if (!PostMessageW(main_window, WM_APP_CHOOSE, reinterpret_cast<WPARAM>(request), 0)) {
        CloseHandle(request->finished);
        delete request;
        return false;
    }
    // GUI exclusively completes this request. In particular, do not wait on
    // cancel_event here: cancellation is delivered to the GUI thread, which
    // closes the choice window and signals finished before this thread frees
    // the request. This also covers cancellation before WM_APP_CHOOSE runs.
    DWORD wait = WaitForSingleObject(request->finished, INFINITE);
    if (wait != WAIT_OBJECT_0) {
        // The handle was created above and is closed only by this thread. A
        // failed wait must not leave a posted pointer to a freed request.
        log("Не удалось дождаться выбора библиотеки.", true);
        return false;
    }
    bool accepted = !request->cancelled;
    if (accepted) selected = request->selected;
    CloseHandle(request->finished);
    delete request;
    return accepted;
}

void App::open_library() {
    if (library_window && IsWindow(library_window)) { SetForegroundWindow(library_window); return; }
    library_window = CreateWindowExW(0, kLibraryClass, L"Менеджер библиотек", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                     CW_USEDEFAULT, CW_USEDEFAULT, 760, 540, main_window, nullptr, instance, nullptr);
    if (library_window) library_refresh();
}

void App::open_settings() {
    if (settings_window && IsWindow(settings_window)) { SetForegroundWindow(settings_window); return; }
    settings_window = CreateWindowExW(0, kSettingsClass, L"Настройки ESP32 Studio", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      CW_USEDEFAULT, CW_USEDEFAULT, 760, 590, main_window, nullptr, instance, nullptr);
}

void App::open_serial() {
    if (serial_window && IsWindow(serial_window)) { SetForegroundWindow(serial_window); return; }
    serial_window = CreateWindowExW(0, kSerialClass, L"Последовательный порт", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                    CW_USEDEFAULT, CW_USEDEFAULT, 760, 540, main_window, nullptr, instance, nullptr);
}

void App::open_wizard() {
    if (wizard_window && IsWindow(wizard_window)) { SetForegroundWindow(wizard_window); return; }
    wizard_window = CreateWindowExW(0, kWizardClass, L"Мастер первого запуска", WS_OVERLAPPEDWINDOW | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                    CW_USEDEFAULT, CW_USEDEFAULT, 780, 570, main_window, nullptr, instance, nullptr);
}

void App::set_wizard_status(const std::string& text) {
    if (wizard_status) SetWindowTextW(wizard_status, widen(text).c_str());
}

static std::wstring window_text(HWND control) {
    if (!control) return {};
    int length = GetWindowTextLengthW(control);
    std::wstring result(length + 1, L'\0');
    GetWindowTextW(control, result.data(), length + 1);
    result.resize(length);
    return result;
}

void App::create_library_controls(HWND window) {
    make_label(window, 0, L"Поиск по имени или provides:Header.h", 15, 10, 400);
    library_search_edit = make_edit(window, ID_LIBRARY_SEARCH, L"", 15, 32, 405);
    make_button(window, ID_LIBRARY_SEARCH_BUTTON, L"Найти", 430, 32, 100);
    make_button(window, ID_LIBRARY_REFRESH, L"Установленные", 540, 32, 125);
    make_button(window, ID_LIBRARY_CLOSE, L"Закрыть", 675, 32, 70);
    library_list = make_list(window, ID_LIBRARY_LIST, 15, 70, 730, 300);
    make_button(window, ID_LIBRARY_INSTALL, L"Установить / обновить", 15, 385, 180);
    make_button(window, ID_LIBRARY_UNINSTALL, L"Удалить выбранную", 205, 385, 170);
    make_label(window, 0, L"Автоустановка при компиляции также использует этот список.", 15, 425, 700);
    EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_app->font_ui), TRUE);
        return TRUE;
    }, 0);
}

void App::library_populate() {
    if (!library_list) return;
    SendMessageW(library_list, LB_RESETCONTENT, 0, 0);
    if (library_mode == 0) {
        for (const auto& library : installed_cache) {
            std::wstring text = widen(library.name + "  [" + library.version + "]");
            SendMessageW(library_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
    } else {
        for (const auto& candidate : search_cache) {
            std::wstring text = widen(candidate.specification());
            if (!candidate.architectures.empty()) {
                text += L"  [" + widen(candidate.architectures.front()) + L"]";
            }
            SendMessageW(library_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
    }
}

void App::library_refresh() {
    if (busy) return;
    library_mode = 0;
    library_error.clear();
    std::wstring fqbn = selected_fqbn();
    start_async([this, fqbn] { installed_cache = arduino->installed_libraries(fqbn); },
                [this] { library_populate(); });
}

void App::library_search() {
    if (busy) return;
    std::string query = trim_copy(narrow(window_text(library_search_edit)));
    if (query.empty()) { log("Введите имя библиотеки или provides:Header.h", true); return; }
    library_mode = 1;
    library_error.clear();
    start_async([this, query] {
        search_cache = arduino->search_libraries(query, &library_error);
        if (!library_error.empty()) log("Поиск библиотек: " + library_error, true);
    }, [this] { library_populate(); });
}

void App::library_install() {
    if (busy || !library_list) return;
    LRESULT selection = SendMessageW(library_list, LB_GETCURSEL, 0, 0);
    if (selection == LB_ERR) { log("Выберите библиотеку в списке.", true); return; }
    std::string specification;
    if (library_mode == 1 && static_cast<size_t>(selection) < search_cache.size())
        specification = search_cache[selection].specification();
    else if (library_mode == 0 && static_cast<size_t>(selection) < installed_cache.size())
        specification = installed_cache[selection].name;
    if (specification.empty()) return;
    std::wstring fqbn = selected_fqbn();
    start_async([this, specification, fqbn] { arduino->install_library(specification, fqbn); },
                [this] { library_refresh(); });
}

void App::library_uninstall() {
    if (busy || library_mode != 0 || !library_list) return;
    LRESULT selection = SendMessageW(library_list, LB_GETCURSEL, 0, 0);
    if (selection == LB_ERR || static_cast<size_t>(selection) >= installed_cache.size()) {
        log("Выберите установленную библиотеку.", true);
        return;
    }
    std::string name = installed_cache[selection].name;
    start_async([this, name] { arduino->uninstall_library(name); },
                [this] { library_refresh(); });
}

void App::settings_check_updates() {
    if (busy) return;
    if (settings.update_check_hours > 0)
        next_update_check = GetTickCount64() + static_cast<unsigned long long>(settings.update_check_hours) * 3600000ULL;
    else next_update_check = 0;
    start_async([this] {
        // ESP32 Studio uses pinned local metadata. Refreshing it must not
        // silently download the default Arduino catalog or another core.
        log("Проверка встроенных pinned indexes ESP32 и библиотек...");
        if (!arduino->update_library_index()) return;
        log("Локальные indexes в порядке. Для обновления pinned версий пересоберите приложение.");
    }, [this] { refresh_cache_size(); });
}

void App::reset_arduino() {
    arduino = std::make_unique<ArduinoCLI>(application_directory, settings,
        [this](const std::string& text, bool error) { log(text, error); },
        [this] { return WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0; },
        [this](const std::vector<arduino::Candidate>& candidates, arduino::Candidate& selected) {
            return choose_library(candidates, selected);
        });
    std::string error;
    if (!arduino->write_config(&error)) log(error, true);
}

void App::create_settings_controls(HWND window) {
    make_label(window, 0, L"Каталог данных Arduino CLI", 15, 12, 165);
    HWND data = make_edit(window, ID_SET_DATA, settings.data_dir.c_str(), 185, 10, 540);
    make_label(window, 0, L"Sketchbook", 15, 47, 165);
    HWND sketchbook = make_edit(window, ID_SET_SKETCHBOOK, settings.sketchbook_dir.c_str(), 185, 45, 540);
    make_label(window, 0, L"URL ESP32 index", 15, 82, 165);
    HWND urls = make_edit(window, ID_SET_URLS, settings.additional_urls.c_str(), 185, 80, 540);
    make_label(window, 0, L"Прокси (необязательно)", 15, 117, 165);
    HWND proxy = make_edit(window, ID_SET_PROXY, settings.proxy.c_str(), 185, 115, 540);
    HWND automatic = CreateWindowExW(0, L"BUTTON", L"Автоустановка библиотек при компиляции",
                                     WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 15, 155, 500, 25, window,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SET_AUTO)), nullptr, nullptr);
    SendMessageW(automatic, BM_SETCHECK, settings.auto_install_libraries ? BST_CHECKED : BST_UNCHECKED, 0);
    HWND verbose = CreateWindowExW(0, L"BUTTON", L"Подробный журнал (debug)",
                                   WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 15, 185, 300, 25, window,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SET_VERBOSE)), nullptr, nullptr);
    SendMessageW(verbose, BM_SETCHECK, settings.verbose ? BST_CHECKED : BST_UNCHECKED, 0);
    make_label(window, 0, L"Проверка обновлений (часов)", 15, 225, 165);
    HWND hours = make_edit(window, ID_SET_HOURS, std::to_wstring(settings.update_check_hours).c_str(), 185, 223, 100);
    make_button(window, ID_SET_SAVE, L"Сохранить", 15, 265, 120);
    make_button(window, ID_SET_CANCEL, L"Отмена", 145, 265, 120);
    make_button(window, ID_SET_CHECK_UPDATES, L"Проверить локальные indexes", 275, 265, 190);
    HWND cache = make_label(window, ID_SET_CACHE_LABEL, L"Кэш: рассчитывается...", 15, 315, 500);
    (void)cache;
    make_button(window, ID_SET_CLEAR_CACHE, L"Очистить кэш Arduino CLI", 15, 350, 220);
    make_label(window, 0, L"Кэш отделён от скетчей. Другие ядра автоматически не устанавливаются.", 15, 395, 700);
    make_label(window, 0, L"Разрешён только официальный ESP32 URL для старых настроек;", 15, 420, 700);
    make_label(window, 0, L"другие ядра отклоняются, установка использует bundled index.", 15, 445, 700);
    EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_app->font_ui), TRUE);
        return TRUE;
    }, 0);
    (void)data; (void)sketchbook; (void)urls; (void)proxy; (void)hours;
    refresh_cache_size();
}

void App::settings_save() {
    if (busy || !settings_window) return;
    settings.data_dir = window_text(GetDlgItem(settings_window, ID_SET_DATA));
    settings.sketchbook_dir = window_text(GetDlgItem(settings_window, ID_SET_SKETCHBOOK));
    settings.additional_urls = window_text(GetDlgItem(settings_window, ID_SET_URLS));
    settings.proxy = window_text(GetDlgItem(settings_window, ID_SET_PROXY));
    settings.auto_install_libraries = SendMessageW(GetDlgItem(settings_window, ID_SET_AUTO), BM_GETCHECK, 0, 0) == BST_CHECKED;
    settings.verbose = SendMessageW(GetDlgItem(settings_window, ID_SET_VERBOSE), BM_GETCHECK, 0, 0) == BST_CHECKED;
    std::wstring hours = window_text(GetDlgItem(settings_window, ID_SET_HOURS));
    try { settings.update_check_hours = std::clamp(std::stoi(hours), 0, 8760); }
    catch (...) { settings.update_check_hours = 24; }
    if (settings.data_dir.empty() || settings.sketchbook_dir.empty()) {
        log("Каталог данных и sketchbook не могут быть пустыми.", true);
        return;
    }
    json::Value root;
    root.type = json::Type::Object;
    root.object["dataDir"] = string_value(narrow(settings.data_dir));
    root.object["sketchbookDir"] = string_value(narrow(settings.sketchbook_dir));
    root.object["additionalUrls"] = string_value(narrow(settings.additional_urls));
    root.object["proxy"] = string_value(narrow(settings.proxy));
    root.object["autoInstallLibraries"] = bool_value(settings.auto_install_libraries);
    root.object["verbose"] = bool_value(settings.verbose);
    root.object["updateCheckHours"] = number_value(settings.update_check_hours);
    if (!write_text(settings_file, json::stringify(root))) {
        log("Не удалось сохранить settings.json.", true);
        return;
    }
    reset_arduino();
    if (settings.update_check_hours > 0)
        next_update_check = GetTickCount64() + static_cast<unsigned long long>(settings.update_check_hours) * 3600000ULL;
    else next_update_check = 0;
    refresh_cache_size();
    log("Настройки сохранены.");
}

void App::settings_clear_cache() {
    if (busy) return;
    int answer = MessageBoxW(settings_window,
        L"Удалить кэш arduino15 (ядро ESP32, индексы и загруженные архивы)? Скетчи останутся на месте.",
        L"Очистка кэша", MB_YESNO | MB_ICONWARNING);
    if (answer != IDYES) return;
    Path cache_path(settings.data_dir);
    std::error_code path_error;
    const auto canonical = [&](const Path& path, Path& result) {
        result = std::filesystem::weakly_canonical(path, path_error);
        return !path_error;
    };
    Path normalized_cache, normalized_root, normalized_sketchbook, normalized_app;
    if (!canonical(cache_path, normalized_cache) || !canonical(root_directory, normalized_root) ||
        !canonical(Path(settings.sketchbook_dir), normalized_sketchbook) ||
        !canonical(application_directory, normalized_app)) {
        log("Не удалось безопасно проверить путь кэша: " + path_error.message(), true);
        return;
    }
    Path normalized_app_cache, normalized_legacy_cache;
    if (!canonical(application_directory / L"arduino15", normalized_app_cache) ||
        !canonical(root_directory / L"arduino15", normalized_legacy_cache)) {
        log("Не удалось безопасно проверить путь кэша: " + path_error.message(), true);
        return;
    }
    const auto same_path = [](const Path& left, const Path& right) {
        return path_is_prefix(left, right) && path_is_prefix(right, left);
    };
    const bool inside_app = path_is_prefix(normalized_app, normalized_cache);
    const bool inside_root = path_is_prefix(normalized_root, normalized_cache);
    const bool unsafe_overlap = cache_path.empty() || cache_path == cache_path.root_path() ||
        path_is_prefix(normalized_cache, normalized_root) ||
        path_is_prefix(normalized_cache, normalized_app) ||
        path_is_prefix(normalized_cache, normalized_sketchbook) ||
        path_is_prefix(normalized_sketchbook, normalized_cache) ||
        (inside_app && !same_path(normalized_cache, normalized_app_cache)) ||
        (inside_root && !same_path(normalized_cache, normalized_legacy_cache));
    if (unsafe_overlap) {
        MessageBoxW(settings_window,
                    L"Безопасная очистка запрещена: кэш не может быть корнем диска, sketchbook, родительским каталогом приложения или произвольным каталогом внутри него.",
                    L"ESP32 Studio", MB_OK | MB_ICONWARNING);
        return;
    }
    std::error_code ec;
    // Remove the canonical path that was just validated, rather than a
    // user-supplied path containing '..', a junction, or a symlink.
    std::filesystem::remove_all(normalized_cache, ec);
    if (ec) {
        log("Не удалось полностью очистить кэш: " + ec.message(), true);
        refresh_cache_size();
        return;
    }
    std::filesystem::create_directories(normalized_cache, ec);
    if (ec) log("Не удалось полностью очистить кэш: " + ec.message(), true);
    else log("Кэш Arduino CLI очищен. Скетчи не удалены.");
    refresh_cache_size();
}

DWORD WINAPI serial_reader(LPVOID parameter) {
    App* self = static_cast<App*>(parameter);
    HANDLE handle = self->serial_handle;
    char buffer[2048];
    while (!self->serial_stop.load()) {
        DWORD read = 0;
        BOOL ok = ReadFile(handle, buffer, sizeof(buffer), &read, nullptr);
        if (ok && read > 0) self->append_serial_data(std::string(buffer, read));
        else if (!ok) {
            DWORD error = GetLastError();
            if (error == ERROR_OPERATION_ABORTED || error == ERROR_INVALID_HANDLE) break;
            Sleep(20);
        }
    }
    return 0;
}

void App::create_serial_controls(HWND window) {
    make_label(window, 0, L"Порт", 15, 12, 60);
    serial_port_combo = make_combo(window, ID_SERIAL_PORT, 80, 10, 150);
    std::wstring port = selected_port();
    if (!port.empty()) SetWindowTextW(serial_port_combo, port.c_str());
    make_label(window, 0, L" Baud", 245, 12, 50);
    serial_baud_combo = make_combo(window, ID_SERIAL_BAUD, 300, 10, 120);
    const wchar_t* rates[] = {L"9600", L"57600", L"115200", L"230400", L"500000", L"921600"};
    for (const wchar_t* rate : rates) SendMessageW(serial_baud_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(rate));
    SetWindowTextW(serial_baud_combo, L"115200");
    serial_open_button = make_button(window, ID_SERIAL_OPEN, L"Открыть порт", 435, 10, 130);
    make_button(window, ID_SERIAL_CLEAR, L"Очистить", 575, 10, 100);
    serial_log = make_rich(window, ID_SERIAL_LOG, 15, 50, 730, 300);
    make_label(window, 0, L"Строка для отправки", 15, 365, 150);
    serial_send_edit = make_edit(window, ID_SERIAL_SEND_EDIT, L"", 15, 390, 570);
    make_button(window, ID_SERIAL_SEND, L"Отправить", 595, 390, 110);
    HWND automatic = CreateWindowExW(0, L"BUTTON", L"Автоскролл",
                                     WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 15, 430, 150, 25, window,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SERIAL_AUTO_SCROLL)), nullptr, nullptr);
    SendMessageW(automatic, BM_SETCHECK, BST_CHECKED, 0);
    EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
        HFONT font = (GetWindowLongPtrW(child, GWLP_ID) == ID_SERIAL_LOG) ? g_app->font_mono : g_app->font_ui;
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return TRUE;
    }, 0);
}

void App::serial_open_close() {
    if (serial_handle) {
        serial_close();
        if (serial_open_button) SetWindowTextW(serial_open_button, L"Открыть порт");
        return;
    }
    std::wstring port = window_text(serial_port_combo);
    if (port.empty()) port = selected_port();
    if (port.empty()) { log("Выберите COM-порт для монитора.", true); return; }
    try { serial_baud = std::max(300, std::stoi(window_text(serial_baud_combo))); }
    catch (...) { serial_baud = 115200; }
    std::wstring device = port.rfind(L"\\\\.\\", 0) == 0 ? port : L"\\\\.\\" + port;
    HANDLE handle = CreateFileW(device.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        log("Не удалось открыть " + narrow(port) + ": " + process::windows_error(GetLastError()) +
            ". Проверьте, что порт не занят другой программой.", true);
        return;
    }
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(handle, &dcb)) {
        log("Не удалось прочитать параметры порта.", true);
        CloseHandle(handle);
        return;
    }
    dcb.BaudRate = serial_baud;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    if (!SetCommState(handle, &dcb)) {
        log("Не удалось настроить порт " + narrow(port) + ".", true);
        CloseHandle(handle);
        return;
    }
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = 50;
    timeouts.ReadTotalTimeoutConstant = 100;
    timeouts.ReadTotalTimeoutMultiplier = 0;
    timeouts.WriteTotalTimeoutConstant = 1000;
    timeouts.WriteTotalTimeoutMultiplier = 0;
    SetCommTimeouts(handle, &timeouts);
    PurgeComm(handle, PURGE_RXCLEAR | PURGE_TXCLEAR);
    serial_handle = handle;
    serial_port = port;
    serial_stop = false;
    serial_thread = CreateThread(nullptr, 0, serial_reader, this, 0, nullptr);
    if (!serial_thread) {
        serial_close();
        log("Не удалось запустить поток монитора порта.", true);
        return;
    }
    if (serial_open_button) SetWindowTextW(serial_open_button, L"Закрыть порт");
    log("Монитор порта открыт: " + narrow(port) + " @ " + std::to_string(serial_baud));
}

void App::serial_send() {
    if (!serial_handle) { log("Сначала откройте последовательный порт.", true); return; }
    std::wstring line = window_text(serial_send_edit);
    line += L"\r\n";
    std::string bytes = narrow(line);
    DWORD written = 0;
    if (!WriteFile(serial_handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
        written != bytes.size()) {
        log("Ошибка отправки в порт: " + process::windows_error(GetLastError()), true);
        return;
    }
    SetWindowTextW(serial_send_edit, L"");
}

void App::serial_close() {
    serial_stop = true;
    if (serial_handle) CancelIoEx(serial_handle, nullptr);
    if (serial_thread) {
        WaitForSingleObject(serial_thread, 2000);
        CloseHandle(serial_thread);
        serial_thread = nullptr;
    }
    if (serial_handle) {
        CloseHandle(serial_handle);
        serial_handle = nullptr;
    }
    if (serial_open_button) SetWindowTextW(serial_open_button, L"Открыть порт");
}

void App::append_serial_data(const std::string& text) {
    if (!serial_window || text.empty()) return;
    auto* message = new SerialMessage{text};
    if (!PostMessageW(serial_window, WM_APP_SERIAL_DATA, reinterpret_cast<WPARAM>(message), 0)) delete message;
}

void App::create_wizard_controls(HWND window) {
    make_label(window, 0, L"1. Выберите популярную ESP32-плату", 15, 12, 500);
    wizard_board_combo = make_combo(window, ID_WIZARD_BOARD, 15, 35, 730, 25, false);
    for (const auto& board : boards::curated()) {
        std::wstring name = widen(board.name_ru) + L"  [" + widen(board.fqbn) + L"]";
        SendMessageW(wizard_board_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
    }
    SendMessageW(wizard_board_combo, CB_SETCURSEL, 0, 0);
    make_label(window, 0, L"2. Установка ядра ESP32 и базовых библиотек", 15, 75, 600);
    wizard_progress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_MARQUEE,
                                      15, 105, 730, 25, window,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_WIZARD_PROGRESS)), nullptr, nullptr);
    wizard_status = make_label(window, ID_WIZARD_STATUS, L"Нажмите «Запустить мастер»", 15, 140, 730);
    wizard_log = make_rich(window, ID_WIZARD_LOG, 15, 170, 730, 250);
    wizard_base_libs = CreateWindowExW(0, L"BUTTON", L"Установить базовые библиотеки (ArduinoJson, DHT, GFX, SSD1306, PubSubClient, FastLED, AsyncTCP)",
                                       WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 15, 430, 730, 25, window,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_WIZARD_BASE_LIBS)), nullptr, nullptr);
    SendMessageW(wizard_base_libs, BM_SETCHECK, BST_CHECKED, 0);
    wizard_start_button = make_button(window, ID_WIZARD_START, L"Запустить мастер", 15, 470, 160);
    make_button(window, ID_WIZARD_CANCEL, L"Отмена операции", 185, 470, 150);
    make_button(window, ID_WIZARD_CLOSE, L"Закрыть", 650, 470, 95);
    EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
        int id = static_cast<int>(GetWindowLongPtrW(child, GWLP_ID));
        HFONT font = id == ID_WIZARD_LOG ? g_app->font_mono : g_app->font_ui;
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return TRUE;
    }, 0);
}

void App::wizard_start() {
    if (busy || !wizard_window) return;
    LRESULT board = SendMessageW(wizard_board_combo, CB_GETCURSEL, 0, 0);
    if (board >= 0 && static_cast<size_t>(board) < boards::curated().size())
        SendMessageW(board_combo, CB_SETCURSEL, board, 0);
    std::wstring fqbn = selected_fqbn();
    bool install_base = SendMessageW(wizard_base_libs, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (!confirm_install(fqbn)) {
        set_wizard_status("Установка не запущена; загрузки не начаты.");
        return;
    }
    wizard_succeeded = false;
    SendMessageW(wizard_progress, PBM_SETMARQUEE, TRUE, 30);
    EnableWindow(wizard_start_button, FALSE);
    set_wizard_status("Запуск мастера. Загрузки видны в журнале; другие ядра не будут установлены.");
    start_async([this, fqbn, install_base] {
        bool ok = arduino->ensure_core(fqbn);
        if (ok) ok = arduino->ensure_builtin_tools();
        if (ok) ok = arduino->update_library_index();
        if (ok && install_base) {
            const std::vector<std::string> base = {
                "ArduinoJson", "DHT sensor library", "Adafruit GFX Library",
                "Adafruit SSD1306", "PubSubClient", "FastLED", "AsyncTCP"
            };
            auto installed = arduino->installed_libraries(fqbn);
            for (const auto& name : base) {
                if (WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0) { ok = false; break; }
                bool present = false;
                for (const auto& library : installed)
                    if (sketch::normalize(library.name) == sketch::normalize(name)) present = true;
                if (present) {
                    log("Базовая библиотека уже установлена: " + name);
                    continue;
                }
                if (!arduino->install_library(name, fqbn)) { ok = false; break; }
            }
        }
        wizard_succeeded = ok;
    }, [this] {
        SendMessageW(wizard_progress, PBM_SETMARQUEE, FALSE, 0);
        EnableWindow(wizard_start_button, TRUE);
        if (wizard_succeeded) set_wizard_status("Готово: ESP32 core и выбранные библиотеки установлены. Можно компилировать Blink.");
        else set_wizard_status("Мастер не завершён. Смотрите журнал и повторите операцию.");
        refresh_cache_size();
    });
}

void App::show_choice(ChoiceRequest* request) {
    if (!request) return;
    if (choice_window && IsWindow(choice_window)) choice_finish(false);
    choice_request = request;
    // Cancellation can arrive after the worker posted the message but before
    // this handler runs. Finish through the same path as a user cancellation
    // so the worker is released exactly once.
    if (cancel_event && WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0) {
        choice_finish(false);
        return;
    }
    choice_window = CreateWindowExW(WS_EX_DLGMODALFRAME, kChoiceClass, L"Выберите библиотеку",
                                    WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                    CW_USEDEFAULT, CW_USEDEFAULT, 600, 390, main_window, nullptr, instance, nullptr);
    if (!choice_window) {
        choice_finish(false);
        return;
    }
    make_label(choice_window, 0, L"Несколько библиотек предоставляют этот заголовок. Выберите одну:", 15, 12, 550);
    choice_list = make_list(choice_window, ID_CHOICE_LIST, 15, 40, 560, 240);
    for (const auto& candidate : request->candidates) {
        std::wstring text = widen(candidate.specification());
        if (!candidate.architectures.empty()) text += L"  [" + widen(candidate.architectures.front()) + L"]";
        SendMessageW(choice_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(choice_list, LB_SETCURSEL, 0, 0);
    make_button(choice_window, ID_CHOICE_OK, L"Установить выбранную", 15, 300, 180);
    make_button(choice_window, ID_CHOICE_CANCEL, L"Отмена", 405, 300, 100);
    EnumChildWindows(choice_window, [](HWND child, LPARAM) -> BOOL {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_app->font_ui), TRUE);
        return TRUE;
    }, 0);
}

void App::choice_finish(bool accepted) {
    ChoiceRequest* request = choice_request;
    if (!request) return;
    if (accepted && choice_list) {
        LRESULT selection = SendMessageW(choice_list, LB_GETCURSEL, 0, 0);
        if (selection != LB_ERR && static_cast<size_t>(selection) < request->candidates.size()) {
            request->selected = request->candidates[selection];
            request->cancelled = false;
        } else request->cancelled = true;
    } else request->cancelled = true;

    HWND window = choice_window;
    HANDLE finished = request->finished;
    // Clear GUI ownership before DestroyWindow/SetEvent. The worker can wake
    // and delete request immediately after SetEvent, so no request member may
    // be accessed afterwards.
    choice_request = nullptr;
    choice_window = nullptr;
    choice_list = nullptr;
    if (window && IsWindow(window)) DestroyWindow(window);
    if (finished) SetEvent(finished);
}

LRESULT App::on_main_command(WPARAM wParam, LPARAM lParam) {
    int id = LOWORD(wParam);
    int notification = HIWORD(wParam);
    switch (id) {
        case ID_COMPILE: compile(false); break;
        case ID_UPLOAD: upload_only(); break;
        case ID_COMPILE_UPLOAD: compile(true); break;
        case ID_NEW_SKETCH: new_sketch(); break;
        case ID_OPEN_FOLDER: open_folder(); break;
        case ID_EXTERNAL_EDITOR: open_external_editor(); break;
        case ID_CANCEL: cancel_operation(); break;
        case ID_SAVE_FILE: save_current_file(); break;
        case ID_COPY_LOG: copy_log(); break;
        case ID_CLEAR_LOG: clear_log(); break;
        case ID_LIBRARIES: open_library(); break;
        case ID_SETTINGS: open_settings(); break;
        case ID_SERIAL: open_serial(); break;
        case ID_WIZARD: open_wizard(); break;
        case ID_REFRESH_PORTS: refresh_ports(); break;
        case ID_FILE_LIST:
            if (notification == LBN_SELCHANGE) load_selected_file();
            break;
        case ID_BOARD_COMBO:
            if (notification == CBN_SELCHANGE) SetWindowTextW(status_label, L"Плата выбрана; нажмите «Скомпилировать».");
            break;
        default: break;
    }
    (void)lParam;
    return 0;
}

LRESULT CALLBACK main_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_CREATE:
            g_app->main_window = window;
            return g_app->on_create() ? 0 : -1;
        case WM_COMMAND:
            return g_app->on_main_command(wParam, lParam);
        case WM_SIZE:
            g_app->layout_main();
            return 0;
        case WM_TIMER:
            if (wParam == 1) {
                g_app->refresh_ports();
                if (g_app->next_update_check && GetTickCount64() >= g_app->next_update_check) {
                    if (!g_app->busy) g_app->settings_check_updates();
                    else g_app->next_update_check = GetTickCount64() + 300000ULL;
                }
            }
            return 0;
        case WM_APP_LOG: {
            auto* log_message = reinterpret_cast<LogMessage*>(wParam);
            if (log_message) {
                rich_append(g_app->log_control, log_message->text, log_message->error);
                delete log_message;
            }
            return 0;
        }
        case WM_APP_ASYNC_DONE: {
            auto* async_message = reinterpret_cast<AsyncMessage*>(wParam);
            g_app->busy = false;
            g_app->update_buttons();
            if (async_message) {
                auto done = std::move(async_message->done);
                delete async_message;
                if (done) done();
            }
            return 0;
        }
        case WM_APP_CHOOSE:
            g_app->show_choice(reinterpret_cast<ChoiceRequest*>(wParam));
            return 0;
        case WM_APP_OPEN_WIZARD:
            g_app->open_wizard();
            return 0;
        case WM_CLOSE:
            if (g_app->busy) {
                MessageBoxW(window, L"Операция еще выполняется. Нажмите «Отмена» и дождитесь завершения.",
                            L"ESP32 Studio", MB_OK | MB_ICONINFORMATION);
            } else DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            g_app->shutdown();
            PostQuitMessage(0);
            return 0;
        case WM_ERASEBKGND: {
            RECT rect{};
            GetClientRect(window, &rect);
            HDC dc = reinterpret_cast<HDC>(wParam);
            HBRUSH old = static_cast<HBRUSH>(SelectObject(dc, g_app->background_brush));
            PatBlt(dc, 0, 0, rect.right, rect.bottom, PATCOPY);
            SelectObject(dc, old);
            return 1;
        }
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK library_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_CREATE: g_app->create_library_controls(window); return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_LIBRARY_REFRESH: g_app->library_refresh(); break;
                case ID_LIBRARY_SEARCH_BUTTON: g_app->library_search(); break;
                case ID_LIBRARY_INSTALL: g_app->library_install(); break;
                case ID_LIBRARY_UNINSTALL: g_app->library_uninstall(); break;
                case ID_LIBRARY_CLOSE: DestroyWindow(window); break;
                default: break;
            }
            return 0;
        case WM_CLOSE: DestroyWindow(window); return 0;
        case WM_DESTROY:
            if (g_app->library_window == window) {
                g_app->library_window = nullptr;
                g_app->library_list = nullptr;
                g_app->library_search_edit = nullptr;
            }
            return 0;
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK settings_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_CREATE: g_app->create_settings_controls(window); return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_SET_SAVE: g_app->settings_save(); break;
                case ID_SET_CANCEL: DestroyWindow(window); break;
                case ID_SET_CLEAR_CACHE: g_app->settings_clear_cache(); break;
                case ID_SET_CHECK_UPDATES: g_app->settings_check_updates(); break;
                default: break;
            }
            return 0;
        case WM_CLOSE: DestroyWindow(window); return 0;
        case WM_DESTROY:
            if (g_app->settings_window == window) g_app->settings_window = nullptr;
            return 0;
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK serial_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_CREATE: g_app->create_serial_controls(window); return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_SERIAL_OPEN: g_app->serial_open_close(); break;
                case ID_SERIAL_SEND: g_app->serial_send(); break;
                case ID_SERIAL_CLEAR: if (g_app->serial_log) SetWindowTextW(g_app->serial_log, L""); break;
                default: break;
            }
            return 0;
        case WM_APP_SERIAL_DATA: {
            auto* serial_message = reinterpret_cast<SerialMessage*>(wParam);
            if (serial_message) {
                bool scroll = true;
                HWND automatic = GetDlgItem(window, ID_SERIAL_AUTO_SCROLL);
                if (automatic) scroll = SendMessageW(automatic, BM_GETCHECK, 0, 0) == BST_CHECKED;
                rich_append(g_app->serial_log, serial_message->text, false, scroll);
                delete serial_message;
            }
            return 0;
        }
        case WM_CLOSE: g_app->serial_close(); DestroyWindow(window); return 0;
        case WM_DESTROY:
            g_app->serial_close();
            if (g_app->serial_window == window) {
                g_app->serial_window = nullptr;
                g_app->serial_log = nullptr;
                g_app->serial_port_combo = nullptr;
                g_app->serial_baud_combo = nullptr;
                g_app->serial_send_edit = nullptr;
                g_app->serial_open_button = nullptr;
            }
            return 0;
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK wizard_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_CREATE: g_app->create_wizard_controls(window); return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_WIZARD_START: g_app->wizard_start(); break;
                case ID_WIZARD_CANCEL: g_app->cancel_operation(); break;
                case ID_WIZARD_CLOSE:
                    if (g_app->busy) {
                        g_app->cancel_operation();
                        MessageBoxW(window, L"Операция отменяется. Закройте окно после завершения.", L"ESP32 Studio", MB_OK);
                    } else DestroyWindow(window);
                    break;
                default: break;
            }
            return 0;
        case WM_CLOSE:
            if (g_app->busy) {
                g_app->cancel_operation();
                MessageBoxW(window, L"Операция отменяется. Закройте окно после завершения.", L"ESP32 Studio", MB_OK);
            } else DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            if (g_app->wizard_window == window) {
                g_app->wizard_window = nullptr;
                g_app->wizard_board_combo = nullptr;
                g_app->wizard_progress = nullptr;
                g_app->wizard_status = nullptr;
                g_app->wizard_log = nullptr;
                g_app->wizard_start_button = nullptr;
                g_app->wizard_base_libs = nullptr;
            }
            return 0;
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

LRESULT CALLBACK choice_proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
        case WM_COMMAND:
            if (LOWORD(wParam) == ID_CHOICE_OK ||
                (LOWORD(wParam) == ID_CHOICE_LIST && HIWORD(wParam) == LBN_DBLCLK)) g_app->choice_finish(true);
            else if (LOWORD(wParam) == ID_CHOICE_CANCEL) g_app->choice_finish(false);
            return 0;
        case WM_LBUTTONDBLCLK:
            if (g_app->choice_list && GetFocus() == g_app->choice_list) g_app->choice_finish(true);
            return 0;
        case WM_CLOSE: g_app->choice_finish(false); return 0;
        case WM_DESTROY:
            if (g_app->choice_window == window) {
                g_app->choice_window = nullptr;
                g_app->choice_list = nullptr;
            }
            return 0;
        case WM_DRAWITEM: return draw_item(window, wParam, lParam);
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
            return color_message(window, message, wParam, lParam, g_app->background_brush);
        default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

int run_gui(HINSTANCE instance, LPSTR, int show_command) {
    App application(instance);
    g_app = &application;
    if (!register_class(instance, kMainClass, main_proc) ||
        !register_class(instance, kLibraryClass, library_proc) ||
        !register_class(instance, kSettingsClass, settings_proc) ||
        !register_class(instance, kSerialClass, serial_proc) ||
        !register_class(instance, kWizardClass, wizard_proc) ||
        !register_class(instance, kChoiceClass, choice_proc)) {
        g_app = nullptr;
        return 1;
    }
    HWND window = CreateWindowExW(0, kMainClass, L"ESP32 Studio", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 1280, 850, nullptr, nullptr, instance, nullptr);
    if (!window) {
        g_app = nullptr;
        return 1;
    }
    ShowWindow(window, show_command);
    UpdateWindow(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    g_app = nullptr;
    return static_cast<int>(message.wParam);
}

} // namespace

int esp32studio_run(HINSTANCE instance, LPSTR command_line, int show_command) {
    return run_gui(instance, command_line, show_command);
}
