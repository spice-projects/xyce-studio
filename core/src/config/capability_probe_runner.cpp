#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>

#include "config/capability_probe_runner.h"
#include "config/xyce_capabilities.h"

CapabilityProbeRunner::CapabilityProbeRunner() :
    m_worker([this] { worker_loop(); }) {}

CapabilityProbeRunner::~CapabilityProbeRunner() {
    // stop any active probe and drop the queued round before joining the worker
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
        m_pending.reset();
        if (m_active_stop != nullptr)
            m_active_stop->request_stop();
    }
    m_condition.notify_all();
    if (m_worker.joinable())
        m_worker.join();
}

void CapabilityProbeRunner::set_outcome_callback(OutcomeCallback callback) { m_callback = std::move(callback); }

unsigned CapabilityProbeRunner::generation() const { return m_generation.load(); }

void CapabilityProbeRunner::cancel() {
    // invalidate the round in flight, so its result is discarded when it arrives
    m_generation.fetch_add(1);
    // drop any queued round and stop the active round's probe children
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending.reset();
    if (m_active_stop != nullptr)
        m_active_stop->request_stop();
}

void CapabilityProbeRunner::start(const std::string& xyce_executable_path, const std::string& mpi_launcher_path) {
    // claim the new generation and copy the callback for the queued request
    const auto generation = m_generation.fetch_add(1) + 1;
    const auto callback = m_callback;
    // create the stop source that cancels this round if it is superseded
    auto stop_source = std::make_shared<std::stop_source>();
    // supersede any queued or active round and queue the newest request
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pending.reset();
        if (m_active_stop != nullptr)
            m_active_stop->request_stop();
        // nothing to probe without a binary
        if (!xyce_executable_path.empty())
            m_pending = Request{generation, xyce_executable_path, mpi_launcher_path, callback, std::move(stop_source)};
    }
    // wake the worker for the queued round
    m_condition.notify_one();
}

void CapabilityProbeRunner::worker_loop() {
    // run queued rounds until teardown
    while (true) {
        // the request to run next
        Request request;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            // wait for a queued request or the stop signal
            m_condition.wait(lock, [this] { return m_stop || m_pending.has_value(); });
            // teardown stops the loop before another round starts
            if (m_stop)
                return;
            // take the queued request out so new starts can replace it
            request = std::move(*m_pending);
            m_pending.reset();
            // publish the stop source so cancel can stop the active probe
            m_active_stop = request.stop_source;
        }
        run_request(request);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            // clear the active stop source when the same request finished
            if (m_active_stop == request.stop_source)
                m_active_stop.reset();
        }
    }
}

void CapabilityProbeRunner::run_request(const Request& request) {
    // the stop token that aborts this round's probe children
    const std::stop_token stop_token = request.stop_source->get_token();
    // stop before starting a probe for a superseded round
    if (stop_token.stop_requested())
        return;
    // classify the binary first
    auto capabilities = probe_xyce_capabilities(std::filesystem::path(request.xyce_executable_path), stop_token);
    // a stopped round delivers no outcome
    if (stop_token.stop_requested())
        return;
    // only a parallel-capable binary with a launcher needs the launcher probes
    const bool probe_launcher = capabilities.has_value() && capabilities->is_parallel && !request.mpi_launcher_path.empty();
    // report a serial, failed, or launcherless classification directly
    if (!probe_launcher) {
        // a stopped round delivers no outcome
        if (stop_token.stop_requested())
            return;
        // deliver the final outcome
        if (request.callback)
            request.callback(CapabilityProbeOutcome{request.generation, std::move(capabilities), std::nullopt, std::nullopt, true});
        return;
    }
    // a stopped round delivers no preliminary outcome
    if (stop_token.stop_requested())
        return;
    // deliver the capability classification before the launcher probes finish
    if (request.callback)
        request.callback(CapabilityProbeOutcome{request.generation, capabilities, std::nullopt, std::nullopt, false});
    // probe the launcher slot count and banner concurrently, both stopping with the round
    auto slots_future = std::async(std::launch::async, [&request, stop_token] { return probe_launcher_slot_count(std::filesystem::path(request.mpi_launcher_path), std::filesystem::path(request.xyce_executable_path), stop_token); });
    // the version probe is independent of the slot probe
    auto version_future = std::async(std::launch::async, [&request, stop_token] { return probe_launcher_version(std::filesystem::path(request.mpi_launcher_path), stop_token); });
    // collect the slot count
    auto slots = slots_future.get();
    // collect the launcher identification
    auto version = version_future.get();
    // a stopped round delivers no final outcome
    if (stop_token.stop_requested())
        return;
    // deliver the completed launcher details
    if (request.callback)
        request.callback(CapabilityProbeOutcome{request.generation, std::move(capabilities), slots, std::move(version), true});
}
