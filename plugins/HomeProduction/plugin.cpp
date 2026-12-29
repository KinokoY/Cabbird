#include "session.hpp"
#include "settings.hpp"
#include "ui.hpp"
#include "cabbird/plugin_support/home_names.hpp"

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace {
using namespace cabbird::plugins;
using namespace cabbird::plugins::production;
using namespace cabbird::sdk;
using Clock = std::chrono::steady_clock;

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) {}
    Localizer text;
    ConfigStore config;
    Layout layout;
    const CabbirdCoreServiceV1* core{};
    const CabbirdWindowServiceV1* windows{};
    const CabbirdIl2CppServiceV2* runtime{};
    CabbirdGenerationHandleV1 window{};

    // Render owns the editor. Game receives changes only at command boundaries.
    Settings editor;
    UiState ui;
    std::mutex mutex;
    std::shared_ptr<const View> published = std::make_shared<View>();
    Action command{Action::Refresh};
    std::optional<Settings> changes;

    Session session;
    native::Cache cache;
    Action action{};

    void Warn(std::string_view message) const {
        core->log(core->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(message));
    }
};

CabbirdStatusV1 CABBIRD_CALL Tick(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (!api) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        native::Runtime runtime(*api, &c.cache);
        const auto previousDiagnostic = c.session.view.snapshot.diagnostic;
        c.session.Tick(runtime, c.layout, c.action, Clock::now());
        const auto& view = c.session.view;
        if (!view.snapshot.diagnostic.empty() && previousDiagnostic != view.snapshot.diagnostic)
            c.Warn(view.snapshot.diagnostic);
        if (!c.session.event.empty()) {
            const auto level = c.session.warning ? CABBIRD_CORE_LOG_LEVEL_V1_WARNING : CABBIRD_CORE_LOG_LEVEL_V1_INFO;
            c.core->log(c.core->user, level, StringView("HomeProduction: " + c.session.event));
        }
        return Ok();
    } catch (const std::exception& error) {
        c.Warn(error.what());
        return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL Update(void* raw, double) noexcept {
    auto& c = *static_cast<Context*>(raw);
    auto& run = c.session;
    try {
        std::optional<Settings> changes;
        {
            std::scoped_lock guard(c.mutex);
            c.action = std::exchange(c.command, Action::None);
            changes = std::exchange(c.changes, {});
        }
        if (run.Active() && c.action != Action::Stop) c.action = Action::None;
        if (changes && !run.Active()) run.rules = std::move(*changes);
        if (c.action == Action::None && !run.Active()) {
            if (!changes || (run.view.phase != Phase::Idle && run.view.phase != Phase::Finished)) return;
            run.Preview();
        } else {
            if (c.action == Action::None && Clock::now() < run.next) return;
            const bool executing = run.Active() || c.action == Action::Start;
            const auto status = c.runtime->with_runtime_v2(c.runtime->user, Tick, &c);
            if (!Succeeded(status)) {
                run.Halt(executing ? Phase::Interrupted : Phase::Unavailable);
                c.cache.Clear();
            }
        }
        auto snapshot = std::make_shared<const View>(run.view);
        std::scoped_lock guard(c.mutex);
        c.published.swap(snapshot);
    } catch (...) {
        run.Halt(Phase::Interrupted);
        c.Warn("HomeProduction: update stopped");
    }
}

void CABBIRD_CALL Draw(void* raw, const CabbirdUiServiceV1* ui) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        int visible{};
        if (!ui || !c.window.id || !Succeeded(c.windows->begin(c.windows->user, c.window, 0, &visible))) return;
        struct EndWindow {
            Context& c;
            ~EndWindow() { c.windows->end(c.windows->user, c.window); }
        } end{c};
        if (!visible) return;

        std::shared_ptr<const View> view;
        {
            std::scoped_lock guard(c.mutex);
            view = c.published;
        }
        const auto before = c.editor;
        const auto action = DrawPanel(ui, c.text, c.ui, c.editor, *view);
        float width{}, height{};
        ui->get_window_size(ui->user, &width, &height);
        if (Range(width, 520, 8192) && Range(height, 350, 8192)) {
            c.editor.width = width;
            c.editor.height = height;
        }
        if (before != c.editor) {
            const auto data = Encode(c.editor);
            c.ui.saveFailed = data.dump().size() > kMaxSettingsBytes || !c.config.Queue(data);
        }
        const bool edited = before.facilities != c.editor.facilities || before.autoCollect != c.editor.autoCollect;
        if (edited || action != Action::None) {
            std::scoped_lock guard(c.mutex);
            if (edited || action == Action::Start) c.changes = c.editor;
            if (action != Action::None) c.command = action;
        }
    } catch (...) {}
}

void LoadNames(Context& c) {
    std::size_t size{};
    auto status = c.core->plugin_directory(c.core->user, nullptr, &size);
    if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) return;
    std::u8string path(size, u8'\0');
    status = c.core->plugin_directory(c.core->user, reinterpret_cast<char*>(path.data()), &size);
    if (!Succeeded(status)) return;
    while (!path.empty() && path.back() == u8'\0') path.pop_back();
    home_names::Shared().Load(std::filesystem::path(path) / "assets" / "names.json");
    home_names::Shared().SetLocale(c.text.Locale());
}

CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    try {
        auto c = std::make_unique<Context>(host);
        c->core = Query<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        c->windows = Query<CabbirdWindowServiceV1>(host, CABBIRD_WINDOW_SERVICE_V1_ID);
        const auto ui = Host(host).Query<CabbirdUiServiceV1>(CABBIRD_UI_SERVICE_V1_ID);
        c->runtime = Host(host).Query<CabbirdIl2CppServiceV2>(CABBIRD_IL2CPP_SERVICE_V2_ID, 2).get();
        if (!c->core || !c->core->log || !c->core->plugin_directory ||
            !production::UiAvailable(ui.get()) ||
            !c->windows || !c->windows->register_window || !c->windows->release_window ||
            !c->windows->begin || !c->windows->end ||
            !c->runtime || c->runtime->struct_size < sizeof(*c->runtime) || !c->runtime->with_runtime_v2)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        try {
            c->layout = ReadLayout(host);
        } catch (const std::exception& error) {
            c->Warn(error.what());
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        }
        LoadNames(*c);
        const auto status = c->config.Bind(host, "home-production-settings", Schema());
        if (!Succeeded(status)) return status;
        try {
            if (const auto data = c->config.Read()) c->editor = Decode(*data);
        } catch (const std::exception& error) {
            c->Warn(error.what());
        }
        c->session.rules = c->editor;
        *output = c.release();
        return Ok();
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Start(void* raw) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        const auto title = c.text.Text("window.title", "Home Production");
        CabbirdWindowSpecV1 spec{};
        spec.struct_size = sizeof(spec);
        spec.id = StringView("home-production");
        spec.title = StringView(title);
        spec.initial_width = c.editor.width;
        spec.initial_height = c.editor.height;
        spec.minimum_width = 520;
        spec.minimum_height = 350;
        spec.maximum_width = spec.maximum_height = 8192;
        spec.default_open = 1;
        return c.windows->register_window(c.windows->user, &spec, &c.window);
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

CabbirdStatusV1 CABBIRD_CALL Stop(void* raw, std::uint32_t) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        const bool saved = c.config.Stop();
        if (c.window.id) {
            const auto status = c.windows->release_window(c.windows->user, c.window);
            if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_NOT_FOUND) return status;
            c.window = {};
        }
        return saved ? Ok() : Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) {
        return Status(CABBIRD_STATUS_V1_FAILED);
    }
}

void CABBIRD_CALL Unload(void* raw) noexcept {
    try { delete static_cast<Context*>(raw); } catch (...) {}
}
} // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* d) {
    if (!d || d->struct_size < sizeof(*d) || d->api_major != CABBIRD_PLUGIN_API_V1_MAJOR)
        return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *d = {sizeof(*d), CABBIRD_PLUGIN_API_V1_MAJOR, CABBIRD_PLUGIN_API_V1_MINOR,
        StringView("cabbird.home-production"), StringView("Home Production"),
        StringView("KinoKoY"), StringView("0.1.0"), Load, Start, Stop, Unload, Update, Draw};
    return Ok();
}
