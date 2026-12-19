#include <algorithm>

#include <gtest/gtest.h>

#include "simulation/print_parameters.h"
#include "simulation/simulation_config.h"

TEST(SimulationConfigReplaceGroundChecks, from_xyce_directives_parses_disabled_statement) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS REPLACEGROUND FALSE"});
    // assert
    EXPECT_FALSE(config.replace_ground);
}

TEST(SimulationConfigReplaceGroundChecks, from_xyce_directives_defaults_to_true_without_statement) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP"});
    // assert
    EXPECT_TRUE(config.replace_ground);
}

TEST(SimulationConfigReplaceGroundChecks, to_xyce_directives_emits_disabled_statement) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, false);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find(directives.begin(), directives.end(), ".PREPROCESS REPLACEGROUND FALSE");
    ASSERT_NE(found, directives.end());
}

TEST(SimulationConfigReplaceGroundChecks, disabled_state_round_trips_through_directives) {
    // arrange
    const SimulationConfig input("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, false);
    // act
    const auto directives = input.to_xyce_directives(NetlistTopology{});
    const auto output = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_FALSE(output.replace_ground);
}

TEST(SimulationConfigReplaceGroundChecks, enabled_state_round_trips_through_directives) {
    // arrange
    const SimulationConfig input("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto directives = input.to_xyce_directives(NetlistTopology{});
    const auto output = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_TRUE(output.replace_ground);
}

// remove-unused and add-resistors preprocessing directives

TEST(SimulationConfigRemoveUnusedChecks, from_xyce_directives_defaults_to_absent) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP"});
    // assert
    EXPECT_FALSE(config.remove_unused.has_value());
}

TEST(SimulationConfigRemoveUnusedChecks, from_xyce_directives_parses_statement_without_value) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS REMOVEUNUSED"});
    // assert
    ASSERT_TRUE(config.remove_unused.has_value());
    EXPECT_TRUE(config.remove_unused->empty());
}

TEST(SimulationConfigRemoveUnusedChecks, from_xyce_directives_parses_component_list_value) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS REMOVEUNUSED r,c"});
    // assert
    ASSERT_TRUE(config.remove_unused.has_value());
    EXPECT_EQ(*config.remove_unused, "r,c");
}

TEST(SimulationConfigRemoveUnusedChecks, from_xyce_directives_last_statement_wins) {
    // arrange / act — the RG allows one REMOVEUNUSED line, the parser keeps the last one
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS REMOVEUNUSED r,c", ".PREPROCESS REMOVEUNUSED l"});
    // assert
    ASSERT_TRUE(config.remove_unused.has_value());
    EXPECT_EQ(*config.remove_unused, "l");
}

TEST(SimulationConfigRemoveUnusedChecks, to_xyce_directives_emits_statement_with_value) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true, {}, "r,c");
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find(directives.begin(), directives.end(), ".PREPROCESS REMOVEUNUSED r,c");
    ASSERT_NE(found, directives.end());
}

TEST(SimulationConfigRemoveUnusedChecks, to_xyce_directives_emits_statement_without_value) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true, {}, "");
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find(directives.begin(), directives.end(), ".PREPROCESS REMOVEUNUSED");
    ASSERT_NE(found, directives.end());
}

TEST(SimulationConfigRemoveUnusedChecks, to_xyce_directives_omits_statement_when_absent) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find(directives.begin(), directives.end(), ".PREPROCESS REMOVEUNUSED");
    EXPECT_EQ(found, directives.end());
}

TEST(SimulationConfigRemoveUnusedChecks, configured_value_round_trips_through_directives) {
    // arrange
    SimulationConfig input("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    input.remove_unused = "r,c";
    // act
    const auto directives = input.to_xyce_directives(NetlistTopology{});
    const auto output = SimulationConfig::from_xyce_directives(directives);
    // assert
    ASSERT_TRUE(output.remove_unused.has_value());
    EXPECT_EQ(*output.remove_unused, "r,c");
}

TEST(SimulationConfigAddResistorsChecks, from_xyce_directives_defaults_to_empty) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP"});
    // assert
    EXPECT_TRUE(config.add_resistors.empty());
}

TEST(SimulationConfigAddResistorsChecks, from_xyce_directives_parses_oneterminal_statement) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS ADDRESISTORS ONETERMINAL 1G"});
    // assert
    ASSERT_EQ(config.add_resistors.size(), 1);
    EXPECT_EQ(config.add_resistors[0], "ONETERMINAL 1G");
}

TEST(SimulationConfigAddResistorsChecks, from_xyce_directives_keeps_oneterminal_and_nodcpath_statements) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PREPROCESS ADDRESISTORS ONETERMINAL 1G", ".PREPROCESS ADDRESISTORS NODCPATH 10MEG"});
    // assert: both qualifier variants coexist in source order
    ASSERT_EQ(config.add_resistors.size(), 2);
    EXPECT_EQ(config.add_resistors[0], "ONETERMINAL 1G");
    EXPECT_EQ(config.add_resistors[1], "NODCPATH 10MEG");
}

TEST(SimulationConfigAddResistorsChecks, to_xyce_directives_emits_configured_statements) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true, {}, std::nullopt, {"ONETERMINAL 1G", "NODCPATH 10MEG"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto oneterminal = std::find(directives.begin(), directives.end(), ".PREPROCESS ADDRESISTORS ONETERMINAL 1G");
    const auto nodcpath = std::find(directives.begin(), directives.end(), ".PREPROCESS ADDRESISTORS NODCPATH 10MEG");
    ASSERT_NE(oneterminal, directives.end());
    ASSERT_NE(nodcpath, directives.end());
}

TEST(SimulationConfigAddResistorsChecks, to_xyce_directives_omits_statements_when_absent) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find(directives.begin(), directives.end(), ".PREPROCESS ADDRESISTORS ONETERMINAL 1G");
    EXPECT_EQ(found, directives.end());
}

TEST(SimulationConfigAddResistorsChecks, configured_statements_round_trip_through_directives) {
    // arrange
    SimulationConfig input("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    input.add_resistors = {"ONETERMINAL 1G", "NODCPATH 10MEG"};
    // act
    const auto directives = input.to_xyce_directives(NetlistTopology{});
    const auto output = SimulationConfig::from_xyce_directives(directives);
    // assert
    ASSERT_EQ(output.add_resistors.size(), 2);
    EXPECT_EQ(output.add_resistors[0], "ONETERMINAL 1G");
    EXPECT_EQ(output.add_resistors[1], "NODCPATH 10MEG");
}

TEST(SimulationConfigPreprocessChecks, equality_distinguishes_preprocess_configuration) {
    // arrange
    const SimulationConfig base("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    SimulationConfig with_remove_unused = base;
    with_remove_unused.remove_unused = "r,c";
    SimulationConfig with_add_resistors = base;
    with_add_resistors.add_resistors = {"ONETERMINAL 1G"};
    // assert
    EXPECT_EQ(base, base);
    EXPECT_NE(base, with_remove_unused);
    EXPECT_NE(base, with_add_resistors);
}

// analysis type detection

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_transient) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // assert
    EXPECT_EQ(config.analysis_type, "TRAN");
}

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_ac) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".AC LIN 100 1 1MEG"});
    // assert
    EXPECT_EQ(config.analysis_type, "AC");
}

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_dc) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".DC VIN 0 5 0.1"});
    // assert
    EXPECT_EQ(config.analysis_type, "DC");
}

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_op) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".OP"});
    // assert
    EXPECT_EQ(config.analysis_type, "OP");
}

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_hb) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".HB 1MEG"});
    // assert
    EXPECT_EQ(config.analysis_type, "HB");
}

TEST(SimulationConfigAnalysisChecks, from_xyce_directives_identifies_noise) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".NOISE V(5) V1 LIN 100 1 1MEG"});
    // assert
    EXPECT_EQ(config.analysis_type, "NOISE");
}

TEST(SimulationConfigAnalysisChecks, lin_claims_the_match_before_ac) {
    // arrange
    const std::vector<std::string> directives = {".AC DEC 10 1 1MEG", ".LIN"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    ASSERT_EQ(config.analysis_type, "LIN");
    ASSERT_TRUE(std::holds_alternative<LinSimulationParameters>(config.analysis));
    // the embedded ac sweep was captured by the LIN parameters
    EXPECT_EQ(std::get<LinSimulationParameters>(config.analysis).sweep_mode, "DEC");
}

TEST(SimulationConfigAnalysisChecks, without_analysis_yields_monostate) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({});
    // assert
    EXPECT_EQ(config.analysis_type, "");
    EXPECT_TRUE(std::holds_alternative<std::monostate>(config.analysis));
}

// nodeset round-trip

TEST(SimulationConfigNodesetChecks, transient_round_trip_preserves_nodeset) {
    // arrange
    const std::vector<std::string> input = {".TRAN 1u 1m", ".NODESET V(1)=5 V(2)=3.3"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    const auto reparsed = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_EQ(reparsed.nodeset_parameters, config.nodeset_parameters);
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(1)=5"), directives.end());
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(2)=3.3"), directives.end());
}

TEST(SimulationConfigNodesetChecks, dc_round_trip_preserves_nodeset) {
    // arrange
    const std::vector<std::string> input = {".DC V1 0 5 0.1", ".NODESET 1 3.3"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    const auto reparsed = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_EQ(reparsed.nodeset_parameters, config.nodeset_parameters);
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(1)=3.3"), directives.end());
}

TEST(SimulationConfigNodesetChecks, ac_round_trip_preserves_nodeset) {
    // arrange
    const std::vector<std::string> input = {".AC DEC 10 1 1MEG", ".NODESET V(out)=1.2"};
    const auto config = SimulationConfig::from_xyce_directives(input);
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(out)=1.2"), directives.end());
}

TEST(SimulationConfigNodesetChecks, op_analysis_emits_each_nodeset_once) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".NODESET V(1)=5 V(2)=3.3"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto count = std::count(directives.begin(), directives.end(), ".NODESET V(1)=5");
    EXPECT_EQ(count, 1);
    EXPECT_EQ(std::count(directives.begin(), directives.end(), ".NODESET V(2)=3.3"), 1);
}

TEST(SimulationConfigNodesetChecks, absent_nodeset_emits_no_directive) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find_if(directives.begin(), directives.end(), [](const std::string& directive) { return directive.starts_with(".NODESET"); });
    EXPECT_EQ(found, directives.end());
}

TEST(SimulationConfigNodesetChecks, nodeset_is_emitted_without_an_analysis) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".NODESET V(1)=5"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_TRUE(std::holds_alternative<std::monostate>(config.analysis));
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V(1)=5"), directives.end());
}

TEST(SimulationConfigNodesetChecks, bare_voltage_node_round_trips_through_dc) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.1", ".NODESET V1=5"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    const auto reparsed = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".NODESET V1=5"), directives.end());
    EXPECT_EQ(reparsed.nodeset_parameters, config.nodeset_parameters);
}

TEST(SimulationConfigNodesetChecks, equality_distinguishes_nodeset_configuration) {
    // arrange
    const auto base = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    const auto with_nodeset = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".NODESET V(1)=5"});
    // assert
    EXPECT_EQ(base, base);
    EXPECT_NE(base, with_nodeset);
}

// unassociated print directives

TEST(SimulationConfigUnassociatedPrintChecks, prints_handled_by_the_analysis_are_not_unassociated) {
    // arrange — a transient analysis handles TRAN prints itself
    const std::vector<std::string> directives = {".TRAN 1u 1m", ".PRINT TRAN V(1)"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_TRUE(config.unassociated_prints.empty());
}

TEST(SimulationConfigUnassociatedPrintChecks, hb_ic_and_hb_startup_prints_are_handled_by_hb_analysis) {
    // arrange — HB_IC and HB_STARTUP prints belong to a harmonic balance analysis
    const std::vector<std::string> directives = {".HB 1MEG 10", ".PRINT HB_IC V(1)", ".PRINT HB_STARTUP I(V1)"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_TRUE(config.unassociated_prints.empty());
}

TEST(SimulationConfigUnassociatedPrintChecks, pce_prints_are_handled_by_dc_analysis) {
    // arrange — the DC parser claims .PRINT PCE into its structured PCE parameters
    const std::vector<std::string> directives = {".DC 0 5 0.1", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_TRUE(config.unassociated_prints.empty());
    ASSERT_TRUE(std::holds_alternative<DCSimulationParameters>(config.analysis));
    EXPECT_TRUE(std::get<DCSimulationParameters>(config.analysis).pce.has_value());
}

TEST(SimulationConfigUnassociatedPrintChecks, pce_prints_are_handled_by_tran_analysis) {
    // arrange — the TRAN parser claims .PRINT PCE into its structured PCE parameters
    const std::vector<std::string> directives = {".TRAN 1u 1m", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    EXPECT_TRUE(config.unassociated_prints.empty());
    ASSERT_TRUE(std::holds_alternative<TransientSimulationParameters>(config.analysis));
    EXPECT_TRUE(std::get<TransientSimulationParameters>(config.analysis).pce.has_value());
}

TEST(SimulationConfigUnassociatedPrintChecks, other_print_types_become_unassociated) {
    // arrange — a DC print under a transient analysis is not handled by it
    const std::vector<std::string> directives = {".TRAN 1u 1m", ".PRINT DC V(1)"};
    // act
    const auto config = SimulationConfig::from_xyce_directives(directives);
    // assert
    ASSERT_EQ(config.unassociated_prints.size(), 1);
    EXPECT_EQ(config.unassociated_prints[0].print_type, "DC");
}

TEST(SimulationConfigUnassociatedPrintChecks, prints_without_analysis_are_unassociated) {
    // arrange / act
    const auto config = SimulationConfig::from_xyce_directives({".PRINT TRAN V(1)"});
    // assert
    ASSERT_EQ(config.unassociated_prints.size(), 1);
    EXPECT_EQ(config.unassociated_prints[0].print_type, "TRAN");
}

TEST(SimulationConfigUnassociatedPrintChecks, unassociated_prints_round_trip_through_directives) {
    // arrange
    const SimulationConfig input("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {PrintParameters("DC", "", "", {"V(1)"}, {})}, true);
    // act
    const auto directives = input.to_xyce_directives(NetlistTopology{});
    // assert
    const auto found = std::find_if(directives.begin(), directives.end(), [](const std::string& d) { return d.find(".PRINT DC V(1)") != std::string::npos; });
    ASSERT_NE(found, directives.end());
}

// legacy OP print normalization

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_statement_normalizes_the_legacy_op_print) {
    // arrange — an OP analysis built from the legacy print_dc_* fields with a duplicated variable; the normalized
    const SimulationConfig config("OP", OpSimulationParameters(true, false, false, {"V(1)", "V(1)"}, "RAW", "dc.raw", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    // assert: variables are de-duplicated and the statement matches the legacy emission
    ASSERT_TRUE(statement.has_value());
    EXPECT_EQ(*statement, ".PRINT DC FORMAT=RAW FILE=dc.raw V(1)");
}

TEST(SimulationConfigAnalysisPrintChecks, legacy_op_print_statement_matches_the_emitted_directive) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(true, false, false, {"V(1)"}, "RAW", "dc.raw", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    const auto directives = std::get<OpSimulationParameters>(config.analysis).to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_TRUE(statement.has_value());
    const auto emitted = std::find_if(directives.begin(), directives.end(), [](const std::string& d) { return d.find(".PRINT DC") == 0; });
    ASSERT_NE(emitted, directives.end());
    EXPECT_EQ(*emitted, *statement);
}

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_parameters_normalizes_the_legacy_op_print) {
    // arrange — legacy OP print fields with a RAW format
    const SimulationConfig config("OP", OpSimulationParameters(true, false, false, {"V(1)"}, "RAW", "dc.raw", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto print_parameters = config.analysis_print_parameters();
    // assert
    ASSERT_TRUE(print_parameters.has_value());
    EXPECT_EQ(print_parameters->print_type, "DC");
    EXPECT_EQ(print_parameters->print_format, "RAW");
    EXPECT_EQ(print_parameters->print_file, "dc.raw");
    EXPECT_EQ(print_parameters->output_variables, std::vector<std::string>({"V(1)"}));
}

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_parameters_is_nullopt_for_the_disabled_legacy_op_print) {
    // arrange — legacy OP print fields with the print disabled
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "CSV", "dc.csv", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    EXPECT_FALSE(config.analysis_print_parameters().has_value());
}

// unassociated print deduplication

TEST(SimulationConfigUnassociatedPrintChecks, op_analysis_does_not_duplicate_its_dc_print) {
    // arrange — a netlist with an .OP analysis and a .PRINT DC directive; the OP parser claims the print into its
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".PRINT DC FORMAT=RAW FILE=dc.raw V(1)"});
    // assert
    ASSERT_EQ(config.analysis_type, "OP");
    ASSERT_TRUE(config.unassociated_prints.empty());
    const auto& print_parameters = std::get<OpSimulationParameters>(config.analysis).print_parameters;
    ASSERT_TRUE(print_parameters.has_value());
    EXPECT_EQ(print_parameters->print_file, "dc.raw");
}

TEST(SimulationConfigUnassociatedPrintChecks, dc_print_stays_unassociated_for_other_analyses) {
    // arrange — a .PRINT DC under a transient analysis is not claimed by the analysis and must remain in the
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT DC FORMAT=RAW FILE=dc.raw V(1)"});
    // assert
    ASSERT_EQ(config.analysis_type, "TRAN");
    ASSERT_EQ(config.unassociated_prints.size(), 1);
    EXPECT_EQ(config.unassociated_prints[0].print_type, "DC");
    EXPECT_EQ(config.unassociated_prints[0].print_file, "dc.raw");
}

// analysis print statement serialization

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_statement_is_nullopt_for_missing_analysis) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    // assert
    EXPECT_FALSE(statement.has_value());
}

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_statement_serializes_the_analysis_print) {
    // arrange — a RAW print with an explicit output file
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", PrintParameters("OP", "RAW", "out.raw", {"V(1)"}, {})), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    // assert
    ASSERT_TRUE(statement.has_value());
    EXPECT_EQ(*statement, ".PRINT OP FORMAT=RAW FILE=out.raw V(1)");
}

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_statement_is_nullopt_without_print) {
    // arrange — an OP analysis with the print disabled
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    // assert
    EXPECT_FALSE(statement.has_value());
}

TEST(SimulationConfigAnalysisPrintChecks, analysis_print_statement_is_a_prefix_of_the_expanded_noise_print) {
    // arrange — a NOISE analysis carrying device noise operators; the Xyce reference guide documents DNI()/DNO() as
    const SimulationConfig config("NOISE", NoiseSimulationParameters("out", "", "V1", "1", "100MEG", "10", "DEC", {DeviceNoiseOperator("DNI", "R1", "")}, "", PrintParameters("NOISE", "RAW", "out.raw", {"INOISE"}, {})), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto statement = config.analysis_print_statement();
    const auto directives = std::get<NoiseSimulationParameters>(config.analysis).to_xyce_directives(NetlistTopology{});
    // find the emitted noise print directive
    const auto emitted = std::find_if(directives.begin(), directives.end(), [](const std::string& d) { return d.find(".PRINT NOISE") == 0; });
    // assert: the analysis print statement is a prefix of the emitted directive
    ASSERT_TRUE(statement.has_value());
    ASSERT_NE(emitted, directives.end());
    EXPECT_EQ(emitted->compare(0, statement->size(), *statement), 0);
    EXPECT_EQ(*statement, ".PRINT NOISE FORMAT=RAW FILE=out.raw INOISE");
    EXPECT_EQ(*emitted, ".PRINT NOISE FORMAT=RAW FILE=out.raw INOISE DNI(R1)");
}

// FFT output file path pattern computation

TEST(SimulationConfigFftPathChecks, fft_pattern_requires_an_analysis) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.fft_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFftPathChecks, fft_pattern_requires_fft_parameters) {
    // arrange — a transient analysis without .FFT directives
    const SimulationConfig config("TRAN", TransientSimulationParameters("1u", "1m", "", "", "", {}, std::nullopt, {}, {}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.fft_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFftPathChecks, fft_pattern_matches_transient_with_fft_parameters) {
    // arrange — a transient analysis carrying one .FFT directive
    const SimulationConfig config("TRAN", TransientSimulationParameters("1u", "1m", "", "", "", {}, std::nullopt, {FftParameters("V(1)", "", "", "", "", "", "", "", "", "")}, {}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.fft_output_file_path_pattern("/tmp/net.cir");
    // assert
    ASSERT_TRUE(pattern.has_value());
    EXPECT_EQ(pattern->generic_string(), "/tmp/net.cir.fft*");
}

TEST(SimulationConfigFftPathChecks, fft_pattern_is_absent_for_other_analyses) {
    // arrange
    const SimulationConfig config("AC", AcSimulationParameters("DEC", "10", "1", "1MEG", "", std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.fft_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

// FOUR output file path pattern computation

TEST(SimulationConfigFourPathChecks, four_pattern_requires_an_analysis) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_requires_four_parameters) {
    // arrange — a transient analysis without .FOUR directives
    const SimulationConfig config("TRAN", TransientSimulationParameters("1u", "1m", "", "", "", {}, std::nullopt, {}, {}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_matches_transient_with_four_parameters) {
    // arrange — a transient analysis carrying one .FOUR directive
    const SimulationConfig config("TRAN", TransientSimulationParameters("1u", "1m", "", "", "", {}, std::nullopt, {}, {FourParameters("1k", {"V(1)"})}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    ASSERT_TRUE(pattern.has_value());
    EXPECT_EQ(pattern->generic_string(), "/tmp/net.cir.four*");
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_ac) {
    // arrange
    const SimulationConfig config("AC", AcSimulationParameters("DEC", "10", "1", "1MEG", "", std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_dc) {
    // arrange
    const SimulationConfig config("DC", DCSimulationParameters("LIN", {DcSweep{"VIN", "0", "5", "0.1", ""}}, "", std::nullopt, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_hb) {
    // arrange
    const SimulationConfig config("HB", HbSimulationParameters({}, {}, std::nullopt, std::nullopt, std::nullopt, std::nullopt, {}, {}), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_lin) {
    // arrange
    const SimulationConfig config("LIN", LinSimulationParameters(true, "SPICE", "S", "RI", "", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_noise) {
    // arrange
    const SimulationConfig config("NOISE", NoiseSimulationParameters("out", "", "V1", "1", "100MEG", "10", "DEC", {DeviceNoiseOperator("DNI", "R1", "")}, "", PrintParameters("NOISE", "RAW", "out.raw", {"INOISE"}, {})), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

TEST(SimulationConfigFourPathChecks, four_pattern_is_absent_for_op) {
    // arrange
    const SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto pattern = config.four_output_file_path_pattern("/tmp/net.cir");
    // assert
    EXPECT_FALSE(pattern.has_value());
}

// PCE print parameter extraction

TEST(SimulationConfigPcePrintChecks, no_analysis_yields_no_pce_print) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    EXPECT_FALSE(config.pce_print_parameters().has_value());
}

TEST(SimulationConfigPcePrintChecks, analysis_without_pce_yields_no_pce_print) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u"});
    // act / assert
    EXPECT_FALSE(config.pce_print_parameters().has_value());
}

TEST(SimulationConfigPcePrintChecks, pce_without_companion_print_yields_nothing) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K"});
    // act / assert
    EXPECT_FALSE(config.pce_print_parameters().has_value());
}

TEST(SimulationConfigPcePrintChecks, tran_with_pce_and_print_yields_the_print) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE FORMAT=CSV FILE=out.csv V(1)"});
    // act
    const auto print = config.pce_print_parameters();
    // assert
    ASSERT_TRUE(print.has_value());
    EXPECT_EQ(print->print_type, "PCE");
    EXPECT_EQ(print->print_format, "CSV");
    EXPECT_EQ(print->print_file, "out.csv");
    ASSERT_EQ(print->output_variables.size(), 1u);
    EXPECT_EQ(print->output_variables[0], "V(1)");
}

TEST(SimulationConfigPcePrintChecks, dc_with_pce_and_print_yields_the_print) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"});
    // act
    const auto print = config.pce_print_parameters();
    // assert
    ASSERT_TRUE(print.has_value());
    EXPECT_EQ(print->print_type, "PCE");
}

// PCE output file path computation

TEST(SimulationConfigPcePathChecks, pce_path_requires_a_companion_print) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    EXPECT_FALSE(path.has_value());
}

TEST(SimulationConfigPcePathChecks, default_format_resolves_next_to_the_netlist) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.PCE.prn");
}

TEST(SimulationConfigPcePathChecks, dc_print_resolves_next_to_the_netlist) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.PCE.prn");
}

TEST(SimulationConfigPcePathChecks, csv_format_resolves_the_csv_suffix) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE FORMAT=CSV V(1)"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.PCE.csv");
}

TEST(SimulationConfigPcePathChecks, tecplot_format_resolves_the_dat_suffix) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE FORMAT=TECPLOT V(1)"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.PCE.dat");
}

TEST(SimulationConfigPcePathChecks, file_option_does_not_change_the_produced_default_file) {
    // arrange — FILE= is removed from every .PRINT statement for the run, the destination is copied after the run instead
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE FILE=out.prn V(1)"});
    // act
    const auto path = config.pce_output_file_path("/tmp/net.cir");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.PCE.prn");
}

// s-parameter output file path computation

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_requires_an_analysis) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    EXPECT_FALSE(path.has_value());
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_is_absent_for_other_analyses) {
    // arrange
    const SimulationConfig config("AC", AcSimulationParameters("DEC", "10", "1", "1MEG", "", std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    EXPECT_FALSE(path.has_value());
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_defaults_to_netlist_plus_s2p_without_file) {
    // arrange — a LIN analysis with the default touchstone format and no FILE=
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act — without FILE= Xyce writes <netlist>.sNp next to the netlist, N being the port count (2 here), so the
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_uses_port_count_for_default_name) {
    // arrange — a 3-port LIN run without FILE=; Xyce writes <netlist>.s3p
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work", 3);
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/net.cir.s3p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_resolves_file_against_working_directory) {
    // arrange — a LIN analysis with an explicit FILE=; Xyce resolves the value against its process cwd, which is the
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "out.s2p", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/work/out.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_falls_back_to_filename_when_file_missing) {
    // arrange — FILENAME= is the HSPICE synonym, accepted only when FILE= is absent
    const auto config = SimulationConfig::from_xyce_directives({".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI FILENAME=synonym.s2p"});
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/work/synonym.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_gives_file_precedence_over_filename) {
    // arrange — both FILE= and FILENAME= carried (direct construction)
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "file.s2p", "", "filename.s2p", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/work/file.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_strips_quoted_file) {
    // arrange — a quote-carrying FILE value (direct construction) is normalized
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", R"("out s2p.s2p")", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/work/out s2p.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_keeps_absolute_file) {
    // arrange — an absolute FILE= value is used verbatim
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "/tmp/abs/out.s2p", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/abs/out.s2p");
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_is_absent_for_non_touchstone_format) {
    // arrange — a LIN run that writes its output in a non-touchstone format
    const SimulationConfig config("LIN", LinSimulationParameters(true, "SPICE", "S", "RI", "out.s2p", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    EXPECT_FALSE(path.has_value());
}

TEST(SimulationConfigSParameterPathChecks, s_parameter_path_resolves_from_parsed_directives) {
    // arrange — a LIN directive set parsed end to end, mirroring the run flow
    const auto config = SimulationConfig::from_xyce_directives({".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI FILE=lin-simple-01.s2p WIDTH=16 PRECISION=8"});
    // act
    const auto path = config.s_parameter_output_file_path("/tmp/net.cir", "/tmp/work");
    // assert
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->generic_string(), "/tmp/work/lin-simple-01.s2p");
}

TEST(SimulationConfigSParameterPathChecks, user_defined_output_is_reported_for_lin_file) {
    // arrange — a LIN analysis with an explicit FILE=
    const auto config = SimulationConfig::from_xyce_directives({".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI FILE=user.s2p"});
    // act
    const bool user_defined = config.s_parameter_output_file_is_user_defined();
    // assert
    EXPECT_TRUE(user_defined);
}

TEST(SimulationConfigSParameterPathChecks, user_defined_output_is_reported_for_lin_filename_synonym) {
    // arrange — FILENAME= is the HSPICE synonym for FILE=
    const auto config = SimulationConfig::from_xyce_directives({".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI FILENAME=user.s2p"});
    // act
    const bool user_defined = config.s_parameter_output_file_is_user_defined();
    // assert
    EXPECT_TRUE(user_defined);
}

TEST(SimulationConfigSParameterPathChecks, user_defined_output_is_absent_for_default_lin_name) {
    // arrange — a LIN analysis without FILE=/FILENAME=
    const auto config = SimulationConfig::from_xyce_directives({".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI"});
    // act
    const bool user_defined = config.s_parameter_output_file_is_user_defined();
    // assert
    EXPECT_FALSE(user_defined);
}

TEST(SimulationConfigSParameterPathChecks, user_defined_output_is_absent_for_other_analyses) {
    // arrange — an AC analysis carries no s-parameter output name
    const auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 1MEG"});
    // act
    const bool user_defined = config.s_parameter_output_file_is_user_defined();
    // assert
    EXPECT_FALSE(user_defined);
}

// produced measurements

TEST(SimulationConfigProducedMeasurementsChecks, no_analysis_produces_nothing) {
    // arrange
    const SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.fourier);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, lin_with_touchstone_format_produces_s_parameters) {
    // arrange
    const SimulationConfig config("LIN", LinSimulationParameters(true, "TOUCHSTONE2", "S", "RI", "", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_TRUE(produced.s_parameters);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, lin_without_touchstone_format_produces_no_s_parameters) {
    // arrange
    const SimulationConfig config("LIN", LinSimulationParameters(true, "SPICE", "S", "RI", "", "", "", "LIN", "101", "1", "100k", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, tran_with_fft_directives_produces_fft) {
    // arrange
    const SimulationConfig config("TRAN", TransientSimulationParameters("1n", "10u", "", "", "", {}, std::nullopt, {FftParameters("V(1)", "", "", "", "", "", "", "", "", "")}, {}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_TRUE(produced.fft);
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, tran_without_fft_directives_produces_no_fft) {
    // arrange
    const SimulationConfig config("TRAN", TransientSimulationParameters("1n", "10u", "", "", "", {}, std::nullopt, {}, {}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, tran_with_four_directives_produces_fourier) {
    // arrange — a transient analysis carrying one .FOUR directive
    const SimulationConfig config("TRAN", TransientSimulationParameters("1n", "10u", "", "", "", {}, std::nullopt, {}, {FourParameters("1k", {"V(1)"})}, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_TRUE(produced.fourier);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, other_analyses_produce_nothing) {
    // arrange
    const SimulationConfig config("AC", AcSimulationParameters("DEC", "10", "1", "1MEG", "", std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_FALSE(produced.s_parameters);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, tran_with_pce_print_produces_pce) {
    // arrange — a transient analysis with the .PCE directive and its companion print
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"});
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_TRUE(produced.pce);
    EXPECT_FALSE(produced.fft);
    EXPECT_FALSE(produced.s_parameters);
}

TEST(SimulationConfigProducedMeasurementsChecks, tran_with_pce_without_print_produces_no_pce) {
    // arrange — a transient analysis with the .PCE directive but no companion print
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1n 10u", ".PCE param=R1 type=normal means=3K std_deviations=1K"});
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_FALSE(produced.pce);
}

TEST(SimulationConfigProducedMeasurementsChecks, dc_with_pce_print_produces_pce) {
    // arrange — a dc analysis with the .PCE directive and its companion print
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PCE param=R1 type=normal means=3K std_deviations=1K", ".PRINT PCE V(1)"});
    // act
    const auto produced = config.produced_measurements();
    // assert
    EXPECT_TRUE(produced.pce);
}

// validate

TEST(SimulationConfigValidationChecks, validate_passes_when_no_steps) {
    // arrange
    const SimulationConfig config("DC", DCSimulationParameters("LIN", {DcSweep{"VIN", "0", "5", "0.1", ""}}, "", std::nullopt, std::nullopt, std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    EXPECT_FALSE(config.validate().has_value());
}

TEST(SimulationConfigValidationChecks, validate_passes_when_step_is_disabled) {
    // arrange
    const StepParameters disabled_step("LIN", "R1", "1k", "10k", "1k", "", {}, "", false);
    const SimulationConfig config("DC", DCSimulationParameters("LIN", {DcSweep{"VIN", "0", "5", "0.1", ""}}, "", std::nullopt, std::nullopt, std::nullopt), {disabled_step}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    EXPECT_FALSE(config.validate().has_value());
}

TEST(SimulationConfigValidationChecks, validate_rejects_step_without_analysis) {
    // arrange — a step is enabled but no primary analysis is configured
    const StepParameters enabled_step("LIN", "R1", "1k", "10k", "1k", "", {}, "", true);
    const SimulationConfig config("", std::monostate{}, {enabled_step}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    const auto error = config.validate();
    ASSERT_TRUE(error.has_value());
    EXPECT_NE(error->find("primary analysis"), std::string::npos);
}

TEST(SimulationConfigValidationChecks, validate_checks_invalid_step_params) {
    // arrange — a step has empty variable
    const StepParameters bad_step("LIST", "", "", "", "", "", {}, "", true);
    const SimulationConfig config("DC", DCSimulationParameters("LIN", {DcSweep{"VIN", "0", "5", "0.1", ""}}, "", std::nullopt, std::nullopt, std::nullopt), {bad_step}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    const auto error = config.validate();
    ASSERT_TRUE(error.has_value());
    EXPECT_NE(error->find("sweep variable"), std::string::npos);
}

TEST(SimulationConfigValidationChecks, validate_passes_with_enabled_step_and_analysis) {
    // arrange
    const StepParameters valid_step("LIN", "R1", "1k", "10k", "1k", "", {}, "", true);
    const SimulationConfig config("DC", DCSimulationParameters("LIN", {DcSweep{"VIN", "0", "5", "0.1", ""}}, "", std::nullopt, std::nullopt, std::nullopt), {valid_step}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act / assert
    EXPECT_FALSE(config.validate().has_value());
}

TEST(SimulationConfigPrintSanitizeChecks, ac_analysis_print_drops_unsupported_wildcards) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 100k", ".PRINT AC FORMAT=RAW V(*) I(*) P(*) IC(*) ID(*)"});
    // assert
    const auto print_parameters = config.analysis_print_parameters();
    ASSERT_TRUE(print_parameters.has_value());
    ASSERT_EQ(print_parameters->output_variables, std::vector<std::string>({"V(*)", "I(*)"}));
}

TEST(SimulationConfigPrintSanitizeChecks, lin_analysis_print_keeps_the_ac_restriction) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 100k", ".LIN SPARCALC=1 FORMAT=TOUCHSTONE2 LINTYPE=S DATAFORMAT=RI FILE=lin.s2p", ".PRINT AC FORMAT=RAW V(*) P(*) IC(*)"});
    // assert
    const auto print_parameters = config.analysis_print_parameters();
    ASSERT_TRUE(print_parameters.has_value());
    ASSERT_EQ(print_parameters->output_variables, std::vector<std::string>({"V(*)"}));
}

TEST(SimulationConfigPrintSanitizeChecks, transient_analysis_print_keeps_power_and_leads) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN FORMAT=RAW V(*) P(*) IC(*)"});
    // assert
    const auto print_parameters = config.analysis_print_parameters();
    ASSERT_TRUE(print_parameters.has_value());
    ASSERT_EQ(print_parameters->output_variables, std::vector<std::string>({"V(*)", "P(*)", "IC(*)"}));
}

TEST(SimulationConfigPrnPrintParametersChecks, collects_std_format_analysis_print) {
    // arrange — dc analysis with std-format print
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PRINT DC FORMAT=STD V(1)"});
    // act
    const auto prn_params = config.prn_print_parameters();
    // assert
    ASSERT_EQ(prn_params.size(), 1u);
    EXPECT_EQ(prn_params[0].print_type, "DC");
    EXPECT_EQ(prn_params[0].print_format, "STD");
}

TEST(SimulationConfigPrnPrintParametersChecks, collects_noindex_format_analysis_print) {
    // arrange — transient analysis with noindex-format print
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN FORMAT=NOINDEX V(1)"});
    // act
    const auto prn_params = config.prn_print_parameters();
    // assert
    ASSERT_EQ(prn_params.size(), 1u);
    EXPECT_EQ(prn_params[0].print_type, "TRAN");
    EXPECT_EQ(prn_params[0].print_format, "NOINDEX");
}

TEST(SimulationConfigPrnPrintParametersChecks, excludes_raw_format) {
    // arrange — analysis with raw-format print
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PRINT DC FORMAT=RAW V(1)"});
    // act
    const auto prn_params = config.prn_print_parameters();
    // assert
    ASSERT_TRUE(prn_params.empty());
}

TEST(SimulationConfigPrnPrintParametersChecks, collects_unassociated_prn_prints) {
    // arrange — analysis print is raw but there is an unassociated print with std format
    const auto config = SimulationConfig::from_xyce_directives({".DC V1 0 5 0.5", ".PRINT DC FORMAT=RAW V(1)", ".PRINT DC FORMAT=GNUPLOT I(R1)"});
    // act
    const auto prn_params = config.prn_print_parameters();
    // assert — the analysis print (raw) is excluded, the unassociated gnuplot print is included
    ASSERT_EQ(prn_params.size(), 1u);
    EXPECT_EQ(prn_params[0].print_format, "GNUPLOT");
}

TEST(PrnOutputSuffixChecks, ac_produces_fd_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("AC");
    // assert
    EXPECT_EQ(suffix, ".FD.prn");
}

TEST(PrnOutputSuffixChecks, ac_ic_produces_td_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("AC_IC");
    // assert
    EXPECT_EQ(suffix, ".TD.prn");
}

TEST(PrnOutputSuffixChecks, dc_produces_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("DC");
    // assert
    EXPECT_EQ(suffix, ".prn");
}

TEST(PrnOutputSuffixChecks, tran_produces_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("TRAN");
    // assert
    EXPECT_EQ(suffix, ".prn");
}

TEST(PrnOutputSuffixChecks, noise_produces_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("NOISE");
    // assert
    EXPECT_EQ(suffix, ".prn");
}

TEST(PrnOutputSuffixChecks, homotopy_produces_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HOMOTOPY");
    // assert
    EXPECT_EQ(suffix, ".prn");
}

TEST(PrnOutputSuffixChecks, es_produces_es_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("ES");
    // assert
    EXPECT_EQ(suffix, ".ES.prn");
}

TEST(PrnOutputSuffixChecks, hb_produces_hb_fd_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HB");
    // assert
    EXPECT_EQ(suffix, ".HB.FD.prn");
}

TEST(PrnOutputSuffixChecks, hb_fd_produces_hb_fd_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HB_FD");
    // assert
    EXPECT_EQ(suffix, ".HB.FD.prn");
}

TEST(PrnOutputSuffixChecks, hb_td_produces_hb_td_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HB_TD");
    // assert
    EXPECT_EQ(suffix, ".HB.TD.prn");
}

TEST(PrnOutputSuffixChecks, hb_ic_produces_hb_ic_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HB_IC");
    // assert
    EXPECT_EQ(suffix, ".hb_ic.prn");
}

TEST(PrnOutputSuffixChecks, hb_startup_produces_startup_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("HB_STARTUP");
    // assert
    EXPECT_EQ(suffix, ".startup.prn");
}

TEST(PrnOutputSuffixChecks, sens_produces_sens_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("SENS");
    // assert
    EXPECT_EQ(suffix, ".SENS.prn");
}

TEST(PrnOutputSuffixChecks, tranadjoint_produces_tradj_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("TRANADJOINT");
    // assert
    EXPECT_EQ(suffix, ".TRADJ.prn");
}

TEST(PrnOutputSuffixChecks, pce_produces_pce_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("PCE");
    // assert
    EXPECT_EQ(suffix, ".PCE.prn");
}

TEST(PrnOutputSuffixChecks, lin_produces_fd_dot_prn) {
    // arrange / act
    const auto suffix = prn_output_suffix("LIN");
    // assert
    EXPECT_EQ(suffix, ".FD.prn");
}

TEST(PrnOutputSuffixChecks, unknown_type_falls_back_to_dot_prn) {
    // arrange / act
    const auto unknown_suffix = prn_output_suffix("UNKNOWN_TYPE");
    const auto empty_suffix = prn_output_suffix("");
    // assert
    EXPECT_EQ(unknown_suffix, ".prn");
    EXPECT_EQ(empty_suffix, ".prn");
}

TEST(CsvOutputSuffixChecks, tran_produces_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("TRAN");
    // assert
    EXPECT_EQ(suffix, ".csv");
}

TEST(CsvOutputSuffixChecks, dc_produces_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("DC");
    // assert
    EXPECT_EQ(suffix, ".csv");
}

TEST(CsvOutputSuffixChecks, ac_produces_fd_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("AC");
    // assert
    EXPECT_EQ(suffix, ".FD.csv");
}

TEST(CsvOutputSuffixChecks, ac_ic_produces_td_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("AC_IC");
    // assert
    EXPECT_EQ(suffix, ".TD.csv");
}

TEST(CsvOutputSuffixChecks, hb_variants_produce_their_own_csv_suffixes) {
    // arrange / act
    const auto hb = csv_output_suffix("HB");
    const auto hb_fd = csv_output_suffix("HB_FD");
    const auto hb_td = csv_output_suffix("HB_TD");
    const auto hb_ic = csv_output_suffix("HB_IC");
    const auto hb_startup = csv_output_suffix("HB_STARTUP");
    // assert
    EXPECT_EQ(hb, ".HB.FD.csv");
    EXPECT_EQ(hb_fd, ".HB.FD.csv");
    EXPECT_EQ(hb_td, ".HB.TD.csv");
    EXPECT_EQ(hb_ic, ".hb_ic.csv");
    EXPECT_EQ(hb_startup, ".startup.csv");
}

TEST(CsvOutputSuffixChecks, noise_produces_noise_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("NOISE");
    // assert
    EXPECT_EQ(suffix, ".NOISE.csv");
}

TEST(CsvOutputSuffixChecks, homotopy_produces_homotopy_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("HOMOTOPY");
    // assert
    EXPECT_EQ(suffix, ".HOMOTOPY.csv");
}

TEST(CsvOutputSuffixChecks, sens_produces_sens_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("SENS");
    // assert
    EXPECT_EQ(suffix, ".SENS.csv");
}

TEST(CsvOutputSuffixChecks, tranadjoint_produces_tradj_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("TRANADJOINT");
    // assert
    EXPECT_EQ(suffix, ".TRADJ.csv");
}

TEST(CsvOutputSuffixChecks, es_produces_es_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("ES");
    // assert
    EXPECT_EQ(suffix, ".ES.csv");
}

TEST(CsvOutputSuffixChecks, pce_produces_pce_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("PCE");
    // assert
    EXPECT_EQ(suffix, ".PCE.csv");
}

TEST(CsvOutputSuffixChecks, lin_produces_fd_dot_csv) {
    // arrange / act
    const auto suffix = csv_output_suffix("LIN");
    // assert
    EXPECT_EQ(suffix, ".FD.csv");
}

TEST(CsvOutputSuffixChecks, unknown_type_falls_back_to_dot_csv) {
    // arrange / act
    const auto unknown_suffix = csv_output_suffix("UNKNOWN_TYPE");
    const auto empty_suffix = csv_output_suffix("");
    const auto lower_suffix = csv_output_suffix("ac");
    // assert
    EXPECT_EQ(unknown_suffix, ".csv");
    EXPECT_EQ(empty_suffix, ".csv");
    EXPECT_EQ(lower_suffix, ".FD.csv");
}

TEST(TecplotOutputSuffixChecks, tran_produces_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("TRAN");
    // assert
    EXPECT_EQ(suffix, ".dat");
}

TEST(TecplotOutputSuffixChecks, dc_produces_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("DC");
    // assert
    EXPECT_EQ(suffix, ".dat");
}

TEST(TecplotOutputSuffixChecks, ac_produces_fd_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("AC");
    // assert
    EXPECT_EQ(suffix, ".FD.dat");
}

TEST(TecplotOutputSuffixChecks, ac_ic_produces_td_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("AC_IC");
    // assert
    EXPECT_EQ(suffix, ".TD.dat");
}

TEST(TecplotOutputSuffixChecks, hb_variants_produce_their_own_dat_suffixes) {
    // arrange / act
    const auto hb = tecplot_output_suffix("HB");
    const auto hb_fd = tecplot_output_suffix("HB_FD");
    const auto hb_td = tecplot_output_suffix("HB_TD");
    const auto hb_ic = tecplot_output_suffix("HB_IC");
    const auto hb_startup = tecplot_output_suffix("HB_STARTUP");
    // assert
    EXPECT_EQ(hb, ".HB.FD.dat");
    EXPECT_EQ(hb_fd, ".HB.FD.dat");
    EXPECT_EQ(hb_td, ".HB.TD.dat");
    EXPECT_EQ(hb_ic, ".hb_ic.dat");
    EXPECT_EQ(hb_startup, ".startup.dat");
}

TEST(TecplotOutputSuffixChecks, noise_produces_noise_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("NOISE");
    // assert
    EXPECT_EQ(suffix, ".NOISE.dat");
}

TEST(TecplotOutputSuffixChecks, homotopy_produces_homotopy_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("HOMOTOPY");
    // assert
    EXPECT_EQ(suffix, ".HOMOTOPY.dat");
}

TEST(TecplotOutputSuffixChecks, sens_produces_sens_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("SENS");
    // assert
    EXPECT_EQ(suffix, ".SENS.dat");
}

TEST(TecplotOutputSuffixChecks, tranadjoint_produces_tradj_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("TRANADJOINT");
    // assert
    EXPECT_EQ(suffix, ".TRADJ.dat");
}

TEST(TecplotOutputSuffixChecks, es_produces_es_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("ES");
    // assert
    EXPECT_EQ(suffix, ".ES.dat");
}

TEST(TecplotOutputSuffixChecks, pce_produces_pce_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("PCE");
    // assert
    EXPECT_EQ(suffix, ".PCE.dat");
}

TEST(TecplotOutputSuffixChecks, lin_produces_fd_dot_dat) {
    // arrange / act
    const auto suffix = tecplot_output_suffix("LIN");
    // assert
    EXPECT_EQ(suffix, ".FD.dat");
}

TEST(TecplotOutputSuffixChecks, unknown_type_falls_back_to_dot_dat) {
    // arrange / act
    const auto unknown_suffix = tecplot_output_suffix("UNKNOWN_TYPE");
    const auto empty_suffix = tecplot_output_suffix("");
    const auto lower_suffix = tecplot_output_suffix("ac");
    // assert
    EXPECT_EQ(unknown_suffix, ".dat");
    EXPECT_EQ(empty_suffix, ".dat");
    EXPECT_EQ(lower_suffix, ".FD.dat");
}

TEST(SimulationConfigOptionsChecks, sensitivity_options_round_trip_through_config) {
    // arrange
    const std::vector<std::string> input = {
        ".TRAN 1u 1m",
        ".SENS objfunc={V(2)} param=R1:R",
        ".OPTIONS SENSITIVITY direct=1 adjoint=0 OUTPUTUNSCALED=false",
    };
    // act
    const auto config = SimulationConfig::from_xyce_directives(input);
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert: the sensitivity options appear exactly once with every key intact
    const auto count = std::count_if(directives.begin(), directives.end(), [](const std::string& directive) { return directive.rfind(".OPTIONS SENSITIVITY", 0) == 0; });
    ASSERT_EQ(count, 1);
    const auto found = std::find(directives.begin(), directives.end(), ".OPTIONS SENSITIVITY direct=1 adjoint=0 OUTPUTUNSCALED=false");
    ASSERT_NE(found, directives.end());
}

TEST(SimulationConfigOptionsChecks, multiple_option_statements_round_trip_through_config) {
    // arrange
    const std::vector<std::string> input = {
        ".OP",
        ".OPTIONS DEVICE GMIN=1e-12 TEMP=25",
        ".OPTIONS DEVICE GMIN=1e-10 SCALE=1.5",
    };
    // act
    const auto config = SimulationConfig::from_xyce_directives(input);
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert: both statements merge into one line with the first value found winning per key
    const auto count = std::count_if(directives.begin(), directives.end(), [](const std::string& directive) { return directive.rfind(".OPTIONS DEVICE", 0) == 0; });
    ASSERT_EQ(count, 1);
    const auto found = std::find(directives.begin(), directives.end(), ".OPTIONS DEVICE GMIN=1e-12 SCALE=1.5 TEMP=25");
    ASSERT_NE(found, directives.end());
}

// analysis print augmentation for the .PLOT directives

TEST(SimulationConfigPlotAugmentChecks, merges_the_quantities_into_an_existing_transient_print) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN FORMAT=RAW V(1)"});
    // act
    config.augment_analysis_print_variables({"V(2)", "I(R1)"}, true);
    // assert — the plotted quantities join the printed ones and the format option survives
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "V(2)", "I(R1)"}));
    ASSERT_EQ(config.analysis_print_parameters()->print_format, "RAW");
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_quantity_that_is_already_printed_once) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(1)"});
    // act
    config.augment_analysis_print_variables({"V(1)", "V(2)"}, true);
    // assert
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "V(2)"}));
}

TEST(SimulationConfigPlotAugmentChecks, compares_the_printed_quantities_case_insensitively) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(out)"});
    // act
    config.augment_analysis_print_variables({"v(OUT)"}, true);
    // assert
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(out)"}));
}

TEST(SimulationConfigPlotAugmentChecks, skips_a_quantity_a_printed_wildcard_already_collects) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(*) I(*)"});
    // act
    config.augment_analysis_print_variables({"V(1)", "V(2,N3)", "I(R1)"}, true);
    // assert — the voltage and current wildcards already cover every quantity of their probe family
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(*)", "I(*)"}));
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_quantity_of_another_probe_family_next_to_a_wildcard) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(*)"});
    // act
    config.augment_analysis_print_variables({"V(1)", "P(R1)"}, true);
    // assert
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(*)", "P(R1)"}));
}

TEST(SimulationConfigPlotAugmentChecks, creates_a_transient_print_when_the_netlist_declares_none) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // act
    config.augment_analysis_print_variables({"V(1)", "I(R1)"}, true);
    // assert — the created print carries the print type of the analysis so Xyce produces the analysis output
    ASSERT_EQ(config.analysis_print_statement().value_or(""), ".PRINT TRAN V(1) I(R1)");
}

TEST(SimulationConfigPlotAugmentChecks, creates_a_dc_print_for_an_operating_point_analysis) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".OP"});
    // act
    config.augment_analysis_print_variables({"V(1)"}, true);
    // assert — an operating point analysis prints the DC operating point
    ASSERT_EQ(config.analysis_print_statement().value_or(""), ".PRINT DC V(1)");
}

TEST(SimulationConfigPlotAugmentChecks, creates_no_print_for_a_linear_analysis) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 1k", ".LIN AC 1 0"});
    // act
    config.augment_analysis_print_variables({"V(1)"}, true);
    // assert — a .LIN run writes its touchstone output instead of an analysis print
    ASSERT_EQ(config.analysis_type, "LIN");
    ASSERT_FALSE(config.analysis_print_statement().has_value());
}

TEST(SimulationConfigPlotAugmentChecks, merges_into_the_legacy_operating_point_variable_list) {
    // arrange — the dialog builds an operating point print through the legacy representation
    SimulationConfig config("OP", OpSimulationParameters(true, false, false, {"V(1)"}, "RAW", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    config.augment_analysis_print_variables({"I(R1)"}, true);
    // assert — the quantities join the legacy list and the print keeps the dialog representation
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "I(R1)"}));
    ASSERT_EQ(config.analysis_print_parameters()->print_format, "RAW");
}

TEST(SimulationConfigPlotAugmentChecks, creates_no_print_for_an_operating_point_run_the_user_disabled) {
    // arrange — an operating point analysis with its print turned off
    SimulationConfig config("OP", OpSimulationParameters(false, false, false, {}, "", "", false, "NODESET", "", std::nullopt), {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    config.augment_analysis_print_variables({"V(1)"}, false);
    // assert — the refused creation leaves the disabled print alone
    ASSERT_FALSE(config.analysis_print_statement().has_value());
}

TEST(SimulationConfigPlotAugmentChecks, creates_no_print_without_an_analysis) {
    // arrange — a netlist that only carries the chart directives
    SimulationConfig config("", std::monostate{}, {}, {}, OptionParameters({}, {}, {}, {}, {}), {}, true);
    // act
    config.augment_analysis_print_variables({"V(1)"}, true);
    // assert
    ASSERT_FALSE(config.analysis_print_statement().has_value());
}

TEST(SimulationConfigPlotAugmentChecks, leaves_the_print_untouched_for_an_empty_quantity_list) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // act
    config.augment_analysis_print_variables({}, true);
    // assert — nothing declared means no print is created
    ASSERT_FALSE(config.analysis_print_statement().has_value());
}

TEST(SimulationConfigPlotAugmentChecks, merges_into_an_ac_print) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 1k", ".PRINT AC FORMAT=RAW V(1)"});
    // act
    config.augment_analysis_print_variables({"V(out)"}, true);
    // assert — the quantity behind a plotted expression joins the printed ones
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "V(out)"}));
}

TEST(SimulationConfigPlotAugmentChecks, merges_the_variables_only_once_when_repeated) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m"});
    // act
    config.augment_analysis_print_variables({"V(1)"}, true);
    config.augment_analysis_print_variables({"V(1)", "I(R1)"}, true);
    // assert — the augmentation is idempotent for the quantities it already merged
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "I(R1)"}));
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_lead_current_next_to_a_printed_current_wildcard) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN I(*)"});
    // act
    config.augment_analysis_print_variables({"IC(Q1)", "I(R1)"}, true);
    // assert — the wildcard covers the branch currents but not the lead currents Xyce spells separately
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"I(*)", "IC(Q1)"}));
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_device_parameter_quantity_next_to_a_printed_wildcard) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(*)"});
    // act
    config.augment_analysis_print_variables({"R1:res"}, true);
    // assert — a parameter probe carries no probe name, so no wildcard covers it
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(*)", "R1:res"}));
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_quantity_next_to_a_printed_bare_wildcard) {
    // arrange — a wildcard without a probe name covers nothing
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN (*)"});
    // act
    config.augment_analysis_print_variables({"V(1)"}, true);
    // assert
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"(*)", "V(1)"}));
}

TEST(SimulationConfigPlotAugmentChecks, keeps_a_plotted_noise_operator_that_the_print_stores_beside_its_variables) {
    // arrange — the noise parser moves DNI/DNO tokens out of the output variables into the device noise operators
    auto config = SimulationConfig::from_xyce_directives({".NOISE V(out) V(1)", ".PRINT NOISE FORMAT=RAW DNI(R1) V(1)"});
    ASSERT_TRUE(config.analysis_print_parameters().has_value());
    // act — a chart declares the very same noise operator
    config.augment_analysis_print_variables({"DNI(R1)", "ONOISE(V(1))"}, true);
    // assert — the operator is neither added to the variable list nor emitted twice
    ASSERT_EQ(config.analysis_print_parameters()->output_variables, (std::vector<std::string>{"V(1)", "ONOISE(V(1))"}));
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    const auto print = std::ranges::find_if(directives, [](const std::string& directive) { return directive.rfind(".PRINT NOISE", 0) == 0; });
    ASSERT_NE(print, directives.end());
    // count how often the noise operator appears in the emitted statement
    size_t occurrences = 0;
    for (auto position = print->find("DNI(R1)"); position != std::string::npos; position = print->find("DNI(R1)", position + 1))
        ++occurrences;
    ASSERT_EQ(occurrences, 1);
}

// measure directives across all analyses

TEST(SimulationConfigMeasureChecks, preserves_tran_measure_when_op_is_also_present) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".TRAN 1u 1m", ".MEASURE TRAN vmax MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_tran_measure_when_ac_is_also_present) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".AC DEC 10 1 1k", ".TRAN 1u 1m", ".MEASURE TRAN vmax MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_noise_measure_with_noise_analysis) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".NOISE V(out) V(in) DEC 10 1 1k", ".MEASURE NOISE nmax MAX ONOISE"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE NOISE nmax MAX ONOISE"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_measure_with_hb_analysis) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".HB 1MEG", ".MEASURE TRAN vmax MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_measure_with_lin_analysis) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".LIN", ".AC DEC 10 1 1k", ".MEASURE AC amax MAX VM(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE AC amax MAX VM(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_measure_when_no_analysis_is_declared) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".MEASURE TRAN vmax MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_fft_measure_verbatim) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".MEASURE FFT e ENOB V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE FFT e ENOB V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_meas_synonym_and_qualifiers_verbatim) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".MEAS TRAN vout MAX V(out) DEFAULT_VAL=0"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEAS TRAN vout MAX V(out) DEFAULT_VAL=0"), directives.end());
}

TEST(SimulationConfigMeasureChecks, preserves_multiple_measures_in_original_order) {
    // arrange
    const std::vector<std::string> raw = {".MEASURE TRAN m1 MAX V(1)", ".MEASURE AC m2 MIN VM(2)", ".MEASURE NOISE m3 MAX ONOISE"};
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", raw[0], raw[1], raw[2]});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_EQ(config.measures, raw);
    for (const auto& measure : raw)
        EXPECT_EQ(std::count(directives.begin(), directives.end(), measure), 1);
}

TEST(SimulationConfigMeasureChecks, equality_compares_measures) {
    // arrange
    auto config1 = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".MEASURE TRAN m1 MAX V(1)"});
    auto config2 = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".MEASURE TRAN m2 MAX V(1)"});
    // act / assert
    EXPECT_NE(config1, config2);
    config2.measures = config1.measures;
    EXPECT_EQ(config1, config2);
}

TEST(SimulationConfigMeasureChecks, lowercase_measure_directive_is_collected_verbatim) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".measure tran v MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    ASSERT_EQ(config.measures.size(), 1);
    EXPECT_EQ(config.measures[0], ".measure tran v MAX V(1)");
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".measure tran v MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, measures_survive_other_config_mutations) {
    // arrange
    auto config = SimulationConfig::from_xyce_directives({".TRAN 1u 1m", ".PRINT TRAN V(1)", ".MEASURE TRAN vmax MAX V(1)"});
    // act
    config.augment_analysis_print_variables({"V(2)"}, false);
    const auto error = config.validate();
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    EXPECT_FALSE(error.has_value());
    ASSERT_EQ(config.measures.size(), 1);
    EXPECT_EQ(config.measures[0], ".MEASURE TRAN vmax MAX V(1)");
    EXPECT_NE(std::find(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)"), directives.end());
}

TEST(SimulationConfigMeasureChecks, no_duplicate_measure_when_analysis_has_no_measure_storage) {
    // arrange
    const auto config = SimulationConfig::from_xyce_directives({".OP", ".TRAN 1u 1m", ".MEASURE TRAN vmax MAX V(1)"});
    // act
    const auto directives = config.to_xyce_directives(NetlistTopology{});
    // assert
    const auto count = std::count(directives.begin(), directives.end(), ".MEASURE TRAN vmax MAX V(1)");
    EXPECT_EQ(count, 1);
}
