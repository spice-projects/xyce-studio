#include "app/theme.h"

#include <memory>
#include <vector>

#include "albor/application/application.h"
#include "albor/style/theme.h"
#include "albor/style/theme_builder.h"
#include "albor/ui/ui_node.h"
#include "albor/widgets/theme_controller.h"
#include "albor/window/system_appearance.h"
#include "albor/window/window.h"
#include "core/util.h"

namespace
{
    // the light accents, which is the window surface the system shows in light mode
    albor::Accents light_accents(albor::Color accent) { return albor::Accents{.surface = albor::Color::rgb(0.925f, 0.925f, 0.930f), .on_surface = albor::Color::rgb(0.18f, 0.18f, 0.20f), .accent = accent, .outline = albor::Color::rgb(0.55f, 0.57f, 0.60f)}; }

    // the dark accents, which is the window surface the system shows in dark mode
    albor::Accents dark_accents(albor::Color accent) { return albor::Accents{.surface = albor::Color::rgb(0.125f, 0.125f, 0.135f), .on_surface = albor::Color::rgb(0.92f, 0.94f, 0.96f), .accent = accent, .outline = albor::Color::rgb(0.42f, 0.44f, 0.48f)}; }

    // the preset that reads as the native control set of the platform
    albor::ThemePreset native_preset() {
#if defined(__APPLE__)
        return albor::ThemePreset::Macos;
#elif defined(_WIN32)
        return albor::ThemePreset::Fluent;
#else
        return albor::ThemePreset::Derived;
#endif
    }

    // one window's controller and the appearance its theme was installed with
    struct ThemeRoute
    {
        albor::Application* application = nullptr;
        albor::WindowHandle handle;
        std::weak_ptr<albor::ThemeController> controller;
        albor::SystemAppearance appearance;
    };

    // the routes the application-level appearance handler dispatches over
    std::vector<ThemeRoute>& appearance_routes() {
        // the application owns one appearance slot, so the table lives with the process
        static std::vector<ThemeRoute> routes;
        return routes;
    }

    // register a window's controller and install the application-level dispatcher
    void install_appearance_route(albor::Application& application, const albor::WindowHandle handle, const std::shared_ptr<albor::ThemeController>& controller, const albor::SystemAppearance& appearance) {
        std::vector<ThemeRoute>& routes = appearance_routes();
        // a controller its view released no longer needs a route
        std::erase_if(routes, [](const ThemeRoute& route) { return route.controller.expired(); });
        // a handle that opens again replaces the controller it named before
        std::erase_if(routes, [&application, handle](const ThemeRoute& route) { return route.application == &application && route.handle == handle; });
        // the route carries the appearance the theme was installed with
        routes.push_back(ThemeRoute{.application = &application, .handle = handle, .controller = controller, .appearance = appearance});
        // the application slot forwards every window's appearance change to the table
        application.set_appearance_handler([&application](const albor::WindowHandle changed, const albor::SystemAppearance& changed_appearance) {
            for (ThemeRoute& route : appearance_routes()) {
                // another application or window is not this route's concern
                if (route.application != &application || !(route.handle == changed))
                    continue;
                // a controller the view released has no theme to reinstall
                const std::shared_ptr<albor::ThemeController> locked_controller = route.controller.lock();
                if (locked_controller == nullptr)
                    return;
                // an unchanged report leaves the installed theme alone
                if (changed_appearance == route.appearance)
                    return;
                route.appearance = changed_appearance;
                // the accents follow the system accent, which rebuilds both schemes
                locked_controller->set_accents(light_accents(changed_appearance.accent), dark_accents(changed_appearance.accent));
                // the scheme follows the report, which reinstalls the selected theme
                locked_controller->set_scheme(changed_appearance.scheme);
                // the window background follows the surface the theme resolved
                application.set_window_background(changed, locked_controller->theme().surface());
                return;
            }
        });
    }
} // namespace

std::shared_ptr<albor::ThemeController> studio::install_theme(albor::Application& application, albor::WindowHandle handle) {
    // the window supplies the system appearance the theme follows
    albor::Window* window = application.window(handle);
    // the tree is where the theme installs its bindings
    albor::UiNode* root = application.root(handle);
    // a closed window or a refused tree has nothing to theme
    if (window == nullptr || root == nullptr)
        return nullptr;
    // read the appearance the system currently reports
    const albor::SystemAppearance appearance = window->system_appearance();
    // start with the reported scheme, which the automation build can force
    albor::ColorScheme scheme = appearance.scheme;
#ifdef XYCE_STUDIO_AUTOMATION
    // the scenarios drive both schemes without changing the desktop
    if (const std::optional<std::string> forced = get_environment_variable("XYCE_STUDIO_APPEARANCE"); forced.has_value()) {
        // the dark name selects the dark scheme
        if (*forced == "dark")
            scheme = albor::ColorScheme::Dark;
        // the light name selects the light scheme
        else if (*forced == "light")
            scheme = albor::ColorScheme::Light;
    }
#endif
    // build both schemes from the system accent through the native preset
    auto controller = std::make_shared<albor::ThemeController>(light_accents(appearance.accent), dark_accents(appearance.accent), native_preset());
    // install the starting scheme over the window's tree
    controller->install(*root, scheme);
    // clear the native surface with the same colour the tree draws on
    application.set_window_background(handle, controller->theme().surface());
    // the window joins the application-level appearance route, which every window shares
    install_appearance_route(application, handle, controller, appearance);
    // hand the controller back so the caller keeps the bindings alive
    return controller;
}
