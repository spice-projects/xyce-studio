#pragma once

#include <complex>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "charts/chart_engine.h"
#include "charts/fourier_results.h"
#include "io/xyce_output_file.h"

class XyceOutputFile;

namespace studio
{
    // the zoom window a chart carries, where a negative value reads as the untouched window
    struct LiveZoom
    {
        // the left abscissa ratio
        double left = -1.0;

        // the top ordinate ratio
        double top = -1.0;

        // the right abscissa ratio
        double right = -1.0;

        // the bottom ordinate ratio
        double bottom = -1.0;
    };

    // the selection one chart carries
    struct LiveChartState
    {
        // the chart kind the engine draws
        ChartKind kind = ChartKind::XY;

        // the names of the plotted series
        std::vector<std::string> expressions;

        // the steps the chart keeps active
        std::vector<std::size_t> steps;

        // the zoom window the chart applies
        LiveZoom zoom;
    };

    // one live window as the bridge lists it
    struct LiveWindowInfo
    {
        // the window identity
        std::uint64_t id = 0;

        // the title the window presents
        std::string title;

        // how many datasets the window currently shows
        std::size_t dataset_count = 0;

        // the dataset the window shows, or -1 when it shows the netlist
        int active_dataset = -1;

        // the schematic project directory the window serves, empty standalone
        std::string project_path;
    };

    // one array a dataset exposes through the bridge
    struct LiveArrayDescriptor
    {
        // the stable key the array endpoint names it by
        std::string key;

        // the expression name the array carries
        std::string name;

        // the unit the expression reports
        std::string unit;

        // whether the array holds complex values
        bool complex = false;

        // the total number of samples across every step
        std::size_t samples = 0;

        // the half-open range of every step
        std::vector<std::pair<std::size_t, std::size_t>> steps;
    };

    // one loaded dataset as the bridge lists it
    struct LiveDatasetDescriptor
    {
        // the stable dataset identity
        int id = 0;

        // the title the tab shows
        std::string title;

        // the chart kind the dataset was built for
        ChartKind kind = ChartKind::XY;

        // the analysis the dataset carries
        PlotType plot_type = PlotType::UNKNOWN;

        // the abscissa scale the parser inferred
        AbscissaScale abscissa_scale = AbscissaScale::LINEAR;

        // whether the dataset carries complex signals
        bool is_complex = false;

        // the content revision the snapshot belongs to
        std::uint64_t revision = 0;

        // the file the dataset was parsed from, empty for an in-memory dataset
        std::filesystem::path source_file;

        // whether a private run directory owns the source file
        bool temporary_source = false;

        // the number of steps the dataset carries
        std::size_t step_count = 0;

        // the names of the swept parameters
        std::vector<std::string> step_keys;

        // the swept parameter values, one vector per parameter
        std::vector<std::vector<double>> step_values;

        // the abscissa descriptor
        LiveArrayDescriptor abscissa;

        // the signal descriptors, in manager order without the abscissa
        std::vector<LiveArrayDescriptor> expressions;

        // the chart selection the dataset currently shows
        std::vector<LiveChartState> charts;

        // whether the dataset carries Fourier result tables
        bool fourier_available = false;
    };

    // the real values one array snapshot holds
    using LiveRealValues = std::span<const double>;

    // the complex values one array snapshot holds
    using LiveComplexValues = std::span<const std::complex<double>>;

    // one materialized array the bridge can serve
    struct LiveArrayData
    {
        // the descriptor the array was built for
        LiveArrayDescriptor descriptor;

        // the materialized values, over memory the owning dataset keeps alive
        std::variant<LiveRealValues, LiveComplexValues> values;
    };

    // one materialized dataset the bridge can serve
    struct LiveDatasetSnapshot
    {
        // the descriptor the snapshot was built for
        LiveDatasetDescriptor descriptor;

        // the dataset that owns the materialized arrays
        std::shared_ptr<XyceOutputFile> owner;

        // the materialized abscissa
        LiveArrayData abscissa;

        // the materialized signals, in descriptor order
        std::vector<LiveArrayData> expressions;

        // the Fourier tables the dataset carries
        std::vector<fourier::SignalTable> fourier_tables;
    };

    // one measurement query against a dataset
    struct LiveMeasureRequest
    {
        // the target dataset identity
        int dataset_id = 0;

        // the Xyce expression to measure
        std::string expression;

        // the measurement operation
        std::string operation;

        // the optional expected dataset revision
        std::optional<std::uint64_t> revision;

        // the optional step index
        std::optional<std::size_t> step;

        // the optional inclusive lower abscissa bound
        std::optional<double> from;

        // the optional inclusive upper abscissa bound
        std::optional<double> to;
    };

    // one measurement response from a dataset
    struct LiveMeasureResult
    {
        // the outcome of the query
        enum class Status
        {
            Ok,
            NotFound,
            Stale,
            InvalidExpression,
            UnsupportedOperation,
            Failed
        };

        // the outcome the query produced
        Status status = Status::Failed;

        // the current dataset revision
        std::uint64_t revision = 0;

        // the failure diagnostic
        std::string message;

        // the measured expression
        std::string expression;

        // the performed operation
        std::string operation;

        // the numeric value
        double value = 0.0;

        // the inferred unit
        std::string unit;

        // the formatted value with unit
        std::string formatted;

        // the analysis type name
        std::string analysis;

        // the inclusive range the query carried
        std::optional<double> from;

        std::optional<double> to;
    };

    // one chart creation request against a dataset
    struct LivePlotRequest
    {
        // the target dataset identity
        int dataset_id = 0;

        // the expressions to plot
        std::vector<std::string> expressions;

        // the requested chart mode
        std::string mode = "add";

        // the optional expected dataset revision
        std::optional<std::uint64_t> revision;
    };

    // one chart creation response from a dataset
    struct LivePlotResult
    {
        // the outcome of the command
        enum class Status
        {
            Ok,
            NotFound,
            Stale,
            InvalidExpression,
            UnsupportedOperation,
            Failed
        };

        // the outcome the command produced
        Status status = Status::Failed;

        // the current dataset revision
        std::uint64_t revision = 0;

        // the failure diagnostic
        std::string message;

        // the chart index the command created
        std::size_t chart_index = 0;

        // the chart state the command created
        LiveChartState chart;
    };

    // one live shell window as the bridge reads it, always on the ui thread
    class LiveWindow
    {
    public:
        virtual ~LiveWindow() = default;

        // hand out the window identity the bridge names the shell by
        [[nodiscard]] virtual std::uint64_t live_window_id() const = 0;

        // hand out the title the window presents in the bridge listing
        [[nodiscard]] virtual std::string live_window_title() const = 0;

        // hand out the schematic project directory the window serves
        [[nodiscard]] virtual std::string live_project_path() const { return {}; }

        // hand out every dataset the window currently shows
        [[nodiscard]] virtual std::vector<LiveDatasetDescriptor> live_datasets() const = 0;

        // hand out the dataset the window shows, or -1 when it shows the netlist
        [[nodiscard]] virtual int live_active_dataset() const { return -1; }

        // materialize one dataset at the revision the caller read
        [[nodiscard]] virtual std::optional<LiveDatasetSnapshot> live_dataset_snapshot(int dataset_id, std::uint64_t revision) = 0;

        // hand out the current revision of one dataset
        [[nodiscard]] virtual std::optional<std::uint64_t> live_dataset_revision(int dataset_id) const = 0;

        // hand out the Fourier tables of one dataset
        [[nodiscard]] virtual std::optional<std::vector<fourier::SignalTable>> live_fourier_tables(int dataset_id) const = 0;

        // measure one expression on one dataset
        [[nodiscard]] virtual LiveMeasureResult live_measure(const LiveMeasureRequest&) {
            // report the unsupported path
            LiveMeasureResult result;
            result.status = LiveMeasureResult::Status::UnsupportedOperation;
            result.message = "measurement is not supported";
            return result;
        }

        // add one chart to one dataset
        [[nodiscard]] virtual LivePlotResult live_plot(const LivePlotRequest&) {
            // report the unsupported path
            LivePlotResult result;
            result.status = LivePlotResult::Status::UnsupportedOperation;
            result.message = "plotting is not supported";
            return result;
        }
    };
} // namespace studio
