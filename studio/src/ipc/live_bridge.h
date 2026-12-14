#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ipc/live_data.h"

namespace studio
{
    // the loopback HTTP server that publishes the live datasets to the Python client
    class LiveBridge final
    {
    public:
        // the sink that runs a task on the ui thread
        using Dispatcher = std::function<void(std::function<void()>)>;

        // the sink that lists the live windows, called on the ui thread
        using WindowsProvider = std::function<std::vector<LiveWindow*>()>;

        // build the bridge over the ui dispatcher and the window provider
        LiveBridge(Dispatcher dispatcher, WindowsProvider windows);

        LiveBridge(const LiveBridge&) = delete;

        LiveBridge& operator=(const LiveBridge&) = delete;

        ~LiveBridge();

        // bind the loopback endpoint and publish the discovery record
        bool start();

        // bind the endpoint and publish the record into the given directory
        bool start(const std::filesystem::path& discovery_directory);

        // stop the server and remove the discovery record
        void stop();

        // report whether the server is listening
        [[nodiscard]] bool running() const;

        // hand out the endpoint the server listens on
        [[nodiscard]] std::string endpoint() const;

    private:
        // the state the handlers and the client share
        struct Impl;

        // the bridge implementation
        std::shared_ptr<Impl> m_impl;
    };
} // namespace studio
