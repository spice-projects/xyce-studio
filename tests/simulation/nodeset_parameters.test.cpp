#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "netlist/netlist.h"
#include "simulation/nodeset_parameters.h"
#include "simulation/simulation_config.h"

// NodesetEntry

TEST(NodesetEntryChecks, create_nodeset_entry) {
    // arrange
    const NodesetEntry entry("V1", "5");
    // act / assert
    ASSERT_EQ(entry.node, "V1");
    ASSERT_EQ(entry.voltage, "5");
}

TEST(NodesetEntryChecks, equality_operator_equal) {
    // arrange
    const NodesetEntry entry1("V1", "5");
    const NodesetEntry entry2("V1", "5");
    // act
    const bool result = entry1 == entry2;
    // assert
    ASSERT_TRUE(result);
}

TEST(NodesetEntryChecks, equality_operator_different_node) {
    // arrange
    const NodesetEntry entry1("V1", "5");
    const NodesetEntry entry2("V2", "5");
    // act
    const bool result = entry1 == entry2;
    // assert
    ASSERT_FALSE(result);
}

TEST(NodesetEntryChecks, equality_operator_different_voltage) {
    // arrange
    const NodesetEntry entry1("V1", "5");
    const NodesetEntry entry2("V1", "3.3");
    // act
    const bool result = entry1 == entry2;
    // assert
    ASSERT_FALSE(result);
}

// NodesetParameters

TEST(NodesetParametersChecks, default_constructor_returns_empty) {
    // arrange / act
    const NodesetParameters params;
    // assert
    ASSERT_TRUE(params.empty());
    ASSERT_TRUE(params.entries().empty());
}

TEST(NodesetParametersChecks, constructed_with_entries_is_not_empty) {
    // arrange
    std::vector<NodesetEntry> entries = {NodesetEntry("out", "1.2")};
    // act
    const NodesetParameters params(std::move(entries));
    // assert
    ASSERT_FALSE(params.empty());
    ASSERT_EQ(params.entries().size(), 1u);
    ASSERT_EQ(params.entries()[0].node, "out");
    ASSERT_EQ(params.entries()[0].voltage, "1.2");
}

TEST(NodesetParametersChecks, empty_directives_returns_empty) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({});
    // assert
    ASSERT_TRUE(params.empty());
}

TEST(NodesetParametersChecks, no_nodeset_directives_returns_empty) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".OP", ".TRAN 1u 1m", ".IC V(1)=2"});
    // assert
    ASSERT_TRUE(params.empty());
}

TEST(NodesetParametersChecks, parses_v_form) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET V(out)=1.2 V(in)=0.5"});
    // assert
    ASSERT_EQ(params.entries().size(), 2u);
    ASSERT_EQ(params.entries()[0].node, "out");
    ASSERT_EQ(params.entries()[0].voltage, "1.2");
    ASSERT_EQ(params.entries()[1].node, "in");
    ASSERT_EQ(params.entries()[1].voltage, "0.5");
}

TEST(NodesetParametersChecks, parses_bare_voltage_node_form) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET V1=5 V2=3.3"});
    // assert
    ASSERT_EQ(params.entries().size(), 2u);
    ASSERT_EQ(params.entries()[0].node, "V1");
    ASSERT_EQ(params.entries()[0].voltage, "5");
    ASSERT_EQ(params.entries()[1].node, "V2");
    ASSERT_EQ(params.entries()[1].voltage, "3.3");
}

TEST(NodesetParametersChecks, parses_positional_pair_form) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET 2 3.1"});
    // assert
    ASSERT_EQ(params.entries().size(), 1u);
    ASSERT_EQ(params.entries()[0].node, "2");
    ASSERT_EQ(params.entries()[0].voltage, "3.1");
}

TEST(NodesetParametersChecks, parses_mixed_forms_in_one_line) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET V(2)=3.1 3 1.5"});
    // assert
    ASSERT_EQ(params.entries().size(), 2u);
    ASSERT_EQ(params.entries()[0].node, "2");
    ASSERT_EQ(params.entries()[0].voltage, "3.1");
    ASSERT_EQ(params.entries()[1].node, "3");
    ASSERT_EQ(params.entries()[1].voltage, "1.5");
}

TEST(NodesetParametersChecks, parses_multiple_directives_in_order) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET V(a)=1", ".TRAN 1u 1m", ".nodeset V(b)=2"});
    // assert
    ASSERT_EQ(params.entries().size(), 2u);
    ASSERT_EQ(params.entries()[0].node, "a");
    ASSERT_EQ(params.entries()[1].node, "b");
}

TEST(NodesetParametersChecks, ignores_pair_without_equals_or_value) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET INVALID"});
    // assert
    ASSERT_TRUE(params.empty());
}

TEST(NodesetParametersChecks, ignores_invalid_node_format) {
    // arrange / act
    const auto params = NodesetParameters::from_xyce_directives({".NODESET out=1.2"});
    // assert
    ASSERT_TRUE(params.empty());
}

TEST(NodesetParametersChecks, empty_params_produce_no_directives) {
    // arrange
    const NodesetParameters params;
    // act
    const auto directives = params.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_TRUE(directives.empty());
}

TEST(NodesetParametersChecks, generates_canonical_v_form_directives) {
    // arrange
    const NodesetParameters params({NodesetEntry("out", "1.2"), NodesetEntry("V1", "5")});
    // act
    const auto directives = params.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_EQ(directives.size(), 2u);
    ASSERT_EQ(directives[0], ".NODESET V(out)=1.2");
    ASSERT_EQ(directives[1], ".NODESET V1=5");
}

TEST(NodesetParametersChecks, positional_form_round_trips_as_v_form) {
    // arrange
    const auto parsed = NodesetParameters::from_xyce_directives({".NODESET 2 3.1"});
    // act
    const auto directives = parsed.to_xyce_directives(NetlistTopology{});
    const auto reparsed = NodesetParameters::from_xyce_directives(directives);
    // assert
    ASSERT_EQ(directives.size(), 1u);
    ASSERT_EQ(directives[0], ".NODESET V(2)=3.1");
    ASSERT_EQ(reparsed, parsed);
}

TEST(NodesetParametersChecks, equality_operator_equal) {
    // arrange
    const NodesetParameters params1({NodesetEntry("V1", "5")});
    const NodesetParameters params2({NodesetEntry("V1", "5")});
    // act
    const bool result = params1 == params2;
    // assert
    ASSERT_TRUE(result);
}

TEST(NodesetParametersChecks, equality_operator_different_entries) {
    // arrange
    const NodesetParameters params1({NodesetEntry("V1", "5")});
    const NodesetParameters params2({NodesetEntry("V2", "3.3")});
    // act
    const bool result = params1 == params2;
    // assert
    ASSERT_FALSE(result);
}

// integration with SimulationConfig

TEST(NodesetParametersChecks, simulation_config_parses_nodeset_for_transient) {
    // arrange
    const std::vector<std::string> directives = {".TRAN 1u 1m", ".NODESET V(1)=5"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    ASSERT_FALSE(config.nodeset_parameters.empty());
    ASSERT_EQ(config.nodeset_parameters.entries().size(), 1u);
    ASSERT_EQ(config.nodeset_parameters.entries()[0].node, "1");
    ASSERT_EQ(config.nodeset_parameters.entries()[0].voltage, "5");
}

TEST(NodesetParametersChecks, simulation_config_without_nodeset_returns_empty) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // assert
    ASSERT_TRUE(config.nodeset_parameters.empty());
}

TEST(NodesetParametersChecks, simulation_config_emits_nodeset_for_transient) {
    // arrange
    const std::vector<std::string> input = {".TRAN 1u 1m", ".NODESET V(out)=1.0"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(out)=1.0"), directives.end());
}

TEST(NodesetParametersChecks, simulation_config_emits_nodeset_for_dc) {
    // arrange
    const std::vector<std::string> input = {".DC V1 0 5 0.1", ".NODESET V(out)=1.0"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(out)=1.0"), directives.end());
}

TEST(NodesetParametersChecks, simulation_config_emits_nodeset_for_op_once) {
    // arrange
    const std::vector<std::string> input = {".OP", ".NODESET V(a)=1 V(b)=2"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_EQ(std::count(directives.begin(), directives.end(), ".NODESET V(a)=1"), 1);
    ASSERT_EQ(std::count(directives.begin(), directives.end(), ".NODESET V(b)=2"), 1);
}
