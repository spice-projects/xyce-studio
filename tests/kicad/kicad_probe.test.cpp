#include <gtest/gtest.h>

#include <atomic>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nng/nng.h>
#include <nng/protocol/reqrep0/rep.h>

#include "common/commands/editor_commands.pb.h"
#include "common/envelope.pb.h"
#include "common/types/base_types.pb.h"
#include "common/types/enums.pb.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_probe.h"
#include "schematic/schematic_commands.pb.h"
#include "schematic/schematic_types.pb.h"

TEST(KiCadProbeChecks, translates_a_selected_wire_to_its_net_voltage) {
    // arrange: a fake KiCad server naming the open document, wire selection and netlist
    const std::string url = "ipc:///tmp/xyce_studio_kicad_probe_wire.sock";
    bool server_error = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        for (int index = 0; index < 3; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                kiapi::common::types::DocumentSpecifier* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path("/tmp/project");
                document->mutable_sheet_path()->set_path_human_readable("/");
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetSelection>()) {
                kiapi::common::commands::SelectionResponse selection_response;
                kiapi::schematic::types::SchematicLine line;
                line.mutable_id()->set_value("wire-1");
                line.set_type(kiapi::schematic::types::SLT_WIRE);
                line.mutable_start()->set_x_nm(100);
                line.mutable_start()->set_y_nm(200);
                line.mutable_end()->set_x_nm(300);
                line.mutable_end()->set_y_nm(200);
                selection_response.add_items()->PackFrom(line);
                response.mutable_message()->PackFrom(selection_response);
            }
            else if (request.message().Is<kiapi::schematic::commands::GetSchematicNetlist>()) {
                kiapi::schematic::commands::SchematicNetlistResponse netlist_response;
                kiapi::schematic::types::SchematicNet* net = netlist_response.add_nets();
                net->set_name("Net-(R1-Pad2)");
                kiapi::schematic::types::SchematicNetSheetContents* sheet = net->add_sheets();
                sheet->mutable_path()->set_path_human_readable("/");
                sheet->add_items()->set_value("wire-1");
                response.mutable_message()->PackFrom(netlist_response);
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "", "test-client");
    KiCadProbe probe(connection);
    // act: resolve the selected wire
    std::string error;
    const std::optional<KiCadProbeTarget> target = probe.resolve_target(error);
    server.join();
    // assert: the target names the SPICE-sanitized wire net voltage and its midpoint
    EXPECT_FALSE(server_error);
    ASSERT_TRUE(target.has_value()) << error;
    EXPECT_EQ(target->expression, "V(Net-_R1-Pad2_)");
    EXPECT_EQ(target->project_path, "/tmp/project");
    EXPECT_EQ(target->item_id, "wire-1");
    EXPECT_EQ(target->anchor.x_nm(), 200);
    EXPECT_EQ(target->anchor.y_nm(), 200);
}

TEST(KiCadProbeChecks, translates_labels_and_junctions_and_rejects_buses) {
    // arrange: a fake KiCad server that serves one selection kind per probe call
    const std::string url = "ipc:///tmp/xyce_studio_kicad_probe_labels.sock";
    bool server_error = false;
    std::atomic<int> selection_kind{0};
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        for (int index = 0; index < 17; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                kiapi::common::types::DocumentSpecifier* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path("/tmp/project");
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetSelection>()) {
                kiapi::common::commands::SelectionResponse selection_response;
                const int kind = selection_kind.load();
                if (kind == 0) {
                    kiapi::schematic::types::LocalLabel label;
                    label.mutable_id()->set_value("item-1");
                    label.mutable_position()->set_x_nm(10);
                    label.mutable_position()->set_y_nm(20);
                    selection_response.add_items()->PackFrom(label);
                }
                else if (kind == 1) {
                    kiapi::schematic::types::GlobalLabel label;
                    label.mutable_id()->set_value("item-1");
                    label.mutable_position()->set_x_nm(10);
                    label.mutable_position()->set_y_nm(20);
                    selection_response.add_items()->PackFrom(label);
                }
                else if (kind == 2) {
                    kiapi::schematic::types::HierarchicalLabel label;
                    label.mutable_id()->set_value("item-1");
                    label.mutable_position()->set_x_nm(10);
                    label.mutable_position()->set_y_nm(20);
                    selection_response.add_items()->PackFrom(label);
                }
                else if (kind == 3) {
                    kiapi::schematic::types::DirectiveLabel label;
                    label.mutable_id()->set_value("item-1");
                    label.mutable_position()->set_x_nm(10);
                    label.mutable_position()->set_y_nm(20);
                    selection_response.add_items()->PackFrom(label);
                }
                else if (kind == 4) {
                    kiapi::schematic::types::Junction junction;
                    junction.mutable_id()->set_value("item-1");
                    junction.mutable_position()->set_x_nm(10);
                    junction.mutable_position()->set_y_nm(20);
                    selection_response.add_items()->PackFrom(junction);
                }
                else {
                    kiapi::schematic::types::SchematicLine bus;
                    bus.mutable_id()->set_value("item-1");
                    bus.set_type(kiapi::schematic::types::SLT_BUS);
                    selection_response.add_items()->PackFrom(bus);
                }
                response.mutable_message()->PackFrom(selection_response);
            }
            else if (request.message().Is<kiapi::schematic::commands::GetSchematicNetlist>()) {
                kiapi::schematic::commands::SchematicNetlistResponse netlist_response;
                kiapi::schematic::types::SchematicNet* net = netlist_response.add_nets();
                net->set_name("out");
                kiapi::schematic::types::SchematicNetSheetContents* sheet = net->add_sheets();
                sheet->add_items()->set_value("item-1");
                response.mutable_message()->PackFrom(netlist_response);
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "", "test-client");
    KiCadProbe probe(connection);
    // act: resolve each label kind and junction to the same net voltage
    for (int kind = 0; kind < 5; ++kind) {
        // select the next kind
        selection_kind.store(kind);
        std::string error;
        const std::optional<KiCadProbeTarget> target = probe.resolve_target(error);
        // assert: the selected item resolves to its net expression
        ASSERT_TRUE(target.has_value()) << error;
        EXPECT_EQ(target->expression, "V(out)");
        EXPECT_EQ(target->anchor.x_nm(), 10);
        EXPECT_EQ(target->anchor.y_nm(), 20);
    }
    // act: resolve a bus line, which is not an electrical node
    selection_kind.store(5);
    std::string bus_error;
    const std::optional<KiCadProbeTarget> bus = probe.resolve_target(bus_error);
    server.join();
    // assert: the bus is rejected
    EXPECT_FALSE(server_error);
    EXPECT_FALSE(bus.has_value());
    EXPECT_NE(bus_error.find("cannot be probed"), std::string::npos);
}

TEST(KiCadProbeChecks, translates_a_selected_symbol_to_a_current_expression) {
    // arrange: a fake KiCad server returning a selected symbol
    const std::string url = "ipc:///tmp/xyce_studio_kicad_probe_symbol.sock";
    bool server_error = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        for (int index = 0; index < 2; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                kiapi::common::types::DocumentSpecifier* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path("/tmp/project");
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetSelection>()) {
                kiapi::common::commands::SelectionResponse selection_response;
                kiapi::schematic::types::SchematicSymbolInstance symbol;
                symbol.mutable_id()->set_value("symbol-1");
                symbol.mutable_reference_field()->mutable_text()->set_text("R1");
                symbol.mutable_position()->set_x_nm(500);
                symbol.mutable_position()->set_y_nm(600);
                selection_response.add_items()->PackFrom(symbol);
                response.mutable_message()->PackFrom(selection_response);
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "", "test-client");
    KiCadProbe probe(connection);
    // act: resolve the selected symbol
    std::string error;
    const std::optional<KiCadProbeTarget> target = probe.resolve_target(error);
    server.join();
    // assert: the symbol reference becomes a current expression
    EXPECT_FALSE(server_error);
    ASSERT_TRUE(target.has_value()) << error;
    EXPECT_EQ(target->expression, "I(R1)");
    EXPECT_EQ(target->anchor.x_nm(), 500);
    EXPECT_EQ(target->anchor.y_nm(), 600);
}

TEST(KiCadProbeChecks, rejects_an_empty_selection) {
    // arrange: a fake KiCad server returning no selection items
    const std::string url = "ipc:///tmp/xyce_studio_kicad_probe_empty.sock";
    bool server_error = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        for (int index = 0; index < 2; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                kiapi::common::types::DocumentSpecifier* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path("/tmp/project");
                response.mutable_message()->PackFrom(document_response);
            }
            else {
                kiapi::common::commands::SelectionResponse selection_response;
                response.mutable_message()->PackFrom(selection_response);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "", "test-client");
    KiCadProbe probe(connection);
    // act: resolve an empty selection
    std::string error;
    const std::optional<KiCadProbeTarget> target = probe.resolve_target(error);
    server.join();
    // assert: the probe reports the missing selection
    EXPECT_FALSE(server_error);
    EXPECT_FALSE(target.has_value());
    EXPECT_NE(error.find("no schematic item"), std::string::npos);
}

TEST(KiCadProbeChecks, creates_then_updates_an_annotation) {
    // arrange: a fake KiCad server handling a create flow and an update flow
    const std::string url = "ipc:///tmp/xyce_studio_kicad_probe_annotations.sock";
    bool server_error = false;
    std::promise<void> ready;
    kiapi::schematic::types::SchematicText created_item;
    kiapi::schematic::types::SchematicText updated_item;
    std::string committed_message;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        int request_index = 0;
        for (int index = 0; index < 8; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetItems>()) {
                kiapi::common::commands::GetItemsResponse items_response;
                items_response.set_status(kiapi::common::types::IRS_OK);
                if (index == 4) {
                    kiapi::schematic::types::SchematicText existing;
                    existing.mutable_id()->set_value("text-1");
                    existing.mutable_text()->set_text("old annotation");
                    existing.add_custom_properties()->set_key("xyce.expression");
                    existing.mutable_custom_properties(0)->set_value("V(out)");
                    existing.add_custom_properties()->set_key("xyce.measure");
                    existing.mutable_custom_properties(1)->set_value("rms");
                    items_response.add_items()->PackFrom(existing);
                }
                response.mutable_message()->PackFrom(items_response);
            }
            else if (request.message().Is<kiapi::common::commands::BeginCommit>()) {
                kiapi::common::commands::BeginCommitResponse begin_response;
                begin_response.mutable_id()->set_value("commit-" + std::to_string(request_index++));
                response.mutable_message()->PackFrom(begin_response);
            }
            else if (request.message().Is<kiapi::common::commands::CreateItems>()) {
                kiapi::common::commands::CreateItems create;
                if (!request.message().UnpackTo(&create) || !create.items(0).UnpackTo(&created_item)) {
                    server_error = true;
                    break;
                }
                kiapi::common::commands::CreateItemsResponse create_response;
                create_response.set_status(kiapi::common::types::IRS_OK);
                kiapi::common::commands::ItemCreationResult* result = create_response.add_created_items();
                result->mutable_status()->set_code(kiapi::common::commands::ISC_OK);
                result->mutable_item()->PackFrom(created_item);
                response.mutable_message()->PackFrom(create_response);
            }
            else if (request.message().Is<kiapi::common::commands::UpdateItems>()) {
                kiapi::common::commands::UpdateItems update;
                if (!request.message().UnpackTo(&update) || !update.items(0).UnpackTo(&updated_item)) {
                    server_error = true;
                    break;
                }
                kiapi::common::commands::UpdateItemsResponse update_response;
                update_response.set_status(kiapi::common::types::IRS_OK);
                kiapi::common::commands::ItemUpdateResult* result = update_response.add_updated_items();
                result->mutable_status()->set_code(kiapi::common::commands::ISC_OK);
                result->mutable_item()->PackFrom(updated_item);
                response.mutable_message()->PackFrom(update_response);
            }
            else if (request.message().Is<kiapi::common::commands::EndCommit>()) {
                kiapi::common::commands::EndCommit end;
                if (request.message().UnpackTo(&end))
                    committed_message = end.message();
                response.mutable_message()->PackFrom(kiapi::common::commands::EndCommitResponse{});
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "", "test-client");
    KiCadProbe probe(connection);
    KiCadProbeTarget target;
    target.document.set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
    target.document.mutable_project()->set_name("board");
    target.document.mutable_project()->set_path("/tmp/project");
    target.expression = "V(out)";
    target.item_id = "wire-1";
    target.anchor.set_x_nm(1000);
    target.anchor.set_y_nm(2000);
    KiCadProbeAnnotation annotation;
    annotation.expression = "V(out)";
    annotation.operation = "rms";
    annotation.text = "V(out) RMS: 2.5 V (TRANSIENT)";
    annotation.formatted = "2.5 V";
    annotation.analysis = "TRANSIENT";
    annotation.revision = 4;
    // act: create the annotation, then update it
    std::string error;
    const bool created = probe.write_annotation(target, annotation, error);
    annotation.text = "V(out) RMS: 3.0 V (TRANSIENT)";
    const bool updated = probe.write_annotation(target, annotation, error);
    server.join();
    // assert: the create path staged a simulation-excluded tagged text
    EXPECT_FALSE(server_error);
    ASSERT_TRUE(created) << error;
    ASSERT_TRUE(updated) << error;
    EXPECT_EQ(created_item.text().text(), "V(out) RMS: 2.5 V (TRANSIENT)");
    EXPECT_TRUE(created_item.exclude_from_sim());
    EXPECT_EQ(created_item.text().position().x_nm(), 1271000);
    EXPECT_EQ(created_item.text().position().y_nm(), -1268000);
    EXPECT_EQ(created_item.text().attributes().size().x_nm(), 800000);
    EXPECT_EQ(created_item.text().attributes().size().y_nm(), 800000);
    EXPECT_EQ(created_item.custom_properties_size(), 4);
    EXPECT_EQ(updated_item.id().value(), "text-1");
    EXPECT_EQ(updated_item.text().text(), "V(out) RMS: 3.0 V (TRANSIENT)");
    EXPECT_TRUE(updated_item.exclude_from_sim());
    EXPECT_EQ(committed_message, "Xyce probe annotation updated");
}
