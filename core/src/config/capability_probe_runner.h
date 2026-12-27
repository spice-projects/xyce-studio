#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

#include "config/xyce_capabilities.h"

// what a completed capability detection round observed
struct CapabilityProbeOutcome
{
    // the generation this outcome reports under, so a stale round can be discarded
    unsigned generation;
    // what the binary reported it was built with, empty when it could not be classified
    std::optional<XyceCapabilities> capabilities;
    // the process slots the launcher offered, empty when it reported none
    std::optional<unsigned> available_slots;
    // the launcher's own identification, empty when it could not identify itself
    std::optional<std::string> launcher_version;
    // whether the launcher probes completed, false for the preliminary capability result
    bool launcher_probed = true;
};

// runs one capability detection round at a time on a worker thread so a slow binary never blocks the ui
class CapabilityProbeRunner
{
public:
    // delivers each completed round on the worker thread that finished it, so the view marshals it to the ui thread
    using OutcomeCallback = std::function<void(const CapabilityProbeOutcome&)>;

    CapabilityProbeRunner();

    ~CapabilityProbeRunner();

    CapabilityProbeRunner(const CapabilityProbeRunner&) = delete;

    CapabilityProbeRunner& operator=(const CapabilityProbeRunner&) = delete;

    // set the callback receiving completed rounds, replacing any previous one
    void set_outcome_callback(OutcomeCallback callback);

    // queue a round for the worker without blocking, superseding any round in flight or queued
    void start(const std::string& xyce_executable_path, const std::string& mpi_launcher_path);

    // supersede the queued and active rounds without blocking, stopping their child probes
    void cancel();

    // the generation of the round currently queued or in flight
    [[nodiscard]] unsigned generation() const;

private:
    // one detection round the worker runs
    struct Request
    {
        // the generation this round reports under
        unsigned generation = 0;
        // the Xyce binary to classify
        std::string xyce_executable_path;
        // the launcher to probe when the binary reports MPI support
        std::string mpi_launcher_path;
        // the callback the round is delivered through
        OutcomeCallback callback;
        // the stop source that aborts this round's probe children
        std::shared_ptr<std::stop_source> stop_source;
    };

    // wait for the next round and run it until the runner stops
    void worker_loop();

    // run one round, delivering the capability result before the launcher probes when they are needed
    void run_request(const Request& request);

    // the callback completed rounds are delivered through
    OutcomeCallback m_callback;
    // incremented for every round, identifying which result is current
    std::atomic<unsigned> m_generation{0};
    // guards the queued request, active stop source and stop flag
    std::mutex m_mutex;
    // wakes the worker when a round arrives or the runner stops
    std::condition_variable m_condition;
    // the newest round waiting for the worker, empty when none is queued
    std::optional<Request> m_pending;
    // the stop source of the round the worker is currently running
    std::shared_ptr<std::stop_source> m_active_stop;
    // set when the runner is being destroyed
    bool m_stop = false;
    // the single worker thread that runs queued rounds
    std::thread m_worker;
};
