#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <nng/nng.h>
#include <nng/protocol/reqrep0/rep.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include "common/commands/base_commands.pb.h"
#include "common/commands/editor_commands.pb.h"
#include "common/commands/variant_commands.pb.h"
#include "common/envelope.pb.h"
#include "common/types/base_types.pb.h"
#include "common/types/enums.pb.h"
#include "common/types/jobs.pb.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_session.h"
#include "schematic/schematic_jobs.pb.h"

TEST(KiCadApiConnectionChecks, preserves_the_api_status_code_on_failure) {
    // arrange: a fake server that rejects GetVersion with an unimplemented status
    const std::string url = "ipc:///tmp/xyce_studio_kicad_status_test.sock";
    bool server_error = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        void* data = nullptr;
        size_t size = 0;
        if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
            server_error = true;
            nng_close(socket);
            return;
        }
        kiapi::common::ApiRequest request;
        const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
        nng_free(data, size);
        if (!parsed) {
            server_error = true;
            nng_close(socket);
            return;
        }
        kiapi::common::ApiResponse response;
        response.mutable_header()->set_kicad_token("server-token");
        response.mutable_status()->set_status(kiapi::common::AS_UNIMPLEMENTED);
        response.mutable_status()->set_error_message("not implemented by this server");
        std::string payload;
        response.SerializeToString(&payload);
        if (nng_send(socket, payload.data(), payload.size(), 0) != 0)
            server_error = true;
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection connection(url, "client-token", "test-client");
    // act
    std::optional<kiapi::common::ApiStatusCode> status;
    std::string message;
    try {
        static_cast<void>(connection.get_version());
    }
    catch (const KiCadApiError& error) {
        status = error.status();
        message = error.what();
    }
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    ASSERT_TRUE(status.has_value());
    EXPECT_EQ(*status, kiapi::common::AS_UNIMPLEMENTED);
    EXPECT_NE(message.find("not implemented by this server"), std::string::npos);
}

TEST(KiCadApiNetlistSourceChecks, kicad_11_exports_live_netlist_without_spawning_kicad_cli) {
    // arrange: a fake KiCad 11 server that reports a document and accepts the export job
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-live";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_live.sock";
    bool server_error = false;
    int requests = 0;
    int exports = 0;
    kiapi::schematic::jobs::SchematicNetlistFormat exported_format = kiapi::schematic::jobs::SNF_UNKNOWN;
    std::string exported_variant;
    std::string exported_project_name;
    std::string exported_project_path;
    std::string exported_sheet_path;
    std::string exported_output_path;
    bool requested_binary = false;
    bool open_documents_doctype = false;
    bool variant_document_matched = false;
    bool modified_document_matched = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 8) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_minor(0);
                version_response.mutable_version()->set_patch(0);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocuments command;
                if (!request.message().UnpackTo(&command) || command.type() != kiapi::common::types::DOCTYPE_SCHEMATIC)
                    server_error = true;
                else
                    open_documents_doctype = true;
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                document->mutable_sheet_path()->set_path_human_readable("/child");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::GetCurrentVariant command;
                if (!request.message().UnpackTo(&command))
                    server_error = true;
                else if (command.document().project().name() == "board" && command.document().project().path() == project_dir.string() && command.document().has_sheet_path() && command.document().sheet_path().path_human_readable() == "/child")
                    variant_document_matched = true;
                else
                    server_error = true;
                kiapi::common::commands::CurrentVariantResponse variant_response;
                variant_response.set_name("fast");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedState command;
                if (!request.message().UnpackTo(&command))
                    server_error = true;
                else if (command.document().project().name() == "board" && command.document().project().path() == project_dir.string() && command.document().has_sheet_path() && command.document().sheet_path().path_human_readable() == "/child")
                    modified_document_matched = true;
                else
                    server_error = true;
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_MODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>()) {
                requested_binary = true;
                response.mutable_status()->set_status(kiapi::common::AS_BAD_REQUEST);
                response.mutable_status()->set_error_message("kicad-cli must not be requested in API mode");
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
                if (!request.message().UnpackTo(&command)) {
                    server_error = true;
                    break;
                }
                exports++;
                exported_format = command.format();
                exported_variant = command.variant_name();
                exported_project_name = command.job_settings().document().project().name();
                exported_project_path = command.job_settings().document().project().path();
                exported_sheet_path = command.job_settings().document().sheet_path().path_human_readable();
                exported_output_path = command.job_settings().output_path();
                std::ofstream file(exported_output_path, std::ios::out | std::ios::trunc);
                file << "R1 1 0 1k\n.END\n";
                file.close();
                kiapi::common::types::RunJobResponse job_response;
                job_response.set_status(kiapi::common::types::JS_SUCCESS);
                job_response.add_output_path(exported_output_path);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(job_response);
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
                response.mutable_status()->set_error_message("unexpected test request");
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
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const std::string source_title = source->title();
    const std::filesystem::path working_directory = source->working_directory();
    const auto [reloaded, content] = source->load_netlist();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 8);
    EXPECT_EQ(exports, 1);
    EXPECT_EQ(exported_format, kiapi::schematic::jobs::SNF_SPICE);
    EXPECT_EQ(exported_variant, "fast");
    EXPECT_EQ(exported_project_name, "board");
    EXPECT_EQ(exported_project_path, project_dir.string());
    EXPECT_EQ(exported_sheet_path, "/child");
    EXPECT_TRUE(open_documents_doctype);
    EXPECT_TRUE(variant_document_matched);
    EXPECT_TRUE(modified_document_matched);
    EXPECT_FALSE(requested_binary);
    EXPECT_FALSE(exported_output_path.empty());
    EXPECT_FALSE(std::filesystem::exists(exported_output_path));
    EXPECT_TRUE(reloaded);
    EXPECT_EQ(content, "R1 1 0 1k\n.END\n");
    EXPECT_EQ(source_title, "board.kicad_sch");
    EXPECT_EQ(working_directory, project_dir);
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, consecutive_loads_refresh_live_edits_without_schematic_files) {
    // arrange: a fake server whose live netlist changes between loads while no schematic exists on disk
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-unsaved";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_unsaved.sock";
    bool server_error = false;
    int requests = 0;
    int exports = 0;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 12) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_MODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
                if (!request.message().UnpackTo(&command)) {
                    server_error = true;
                    break;
                }
                exports++;
                std::ofstream file(command.job_settings().output_path(), std::ios::out | std::ios::trunc);
                if (exports == 1)
                    file << "R1 1 0 1k\n.END\n";
                else
                    file << "R1 1 0 2k\n.END\n";
                file.close();
                kiapi::common::types::RunJobResponse job_response;
                job_response.set_status(kiapi::common::types::JS_SUCCESS);
                job_response.add_output_path(command.job_settings().output_path());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(job_response);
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const auto [first_reloaded, first_content] = source->load_netlist();
    const auto [second_reloaded, second_content] = source->load_netlist();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 12);
    EXPECT_EQ(exports, 2);
    EXPECT_FALSE(std::filesystem::exists(project_dir / "board.kicad_sch"));
    EXPECT_TRUE(first_reloaded);
    EXPECT_TRUE(second_reloaded);
    EXPECT_EQ(first_content, "R1 1 0 1k\n.END\n");
    EXPECT_EQ(second_content, "R1 1 0 2k\n.END\n");
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, current_variant_is_queried_before_each_export) {
    // arrange: a fake server whose active variant changes between exports
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-variant";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_variant.sock";
    bool server_error = false;
    int requests = 0;
    std::optional<std::string> current_variant = "fast";
    std::vector<std::string> exported_variants;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 12) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                if (current_variant.has_value())
                    variant_response.set_name(*current_variant);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_UNMODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
                if (!request.message().UnpackTo(&command)) {
                    server_error = true;
                    break;
                }
                exported_variants.push_back(command.variant_name());
                std::ofstream file(command.job_settings().output_path(), std::ios::out | std::ios::trunc);
                file << "R1 1 0 1k\n.END\n";
                file.close();
                kiapi::common::types::RunJobResponse job_response;
                job_response.set_status(kiapi::common::types::JS_SUCCESS);
                job_response.add_output_path(command.job_settings().output_path());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(job_response);
                if (exported_variants.size() == 1)
                    current_variant = std::nullopt;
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    static_cast<void>(source->load_netlist());
    static_cast<void>(source->load_netlist());
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    ASSERT_EQ(exported_variants.size(), 2u);
    EXPECT_EQ(exported_variants.at(0), "fast");
    EXPECT_TRUE(exported_variants.at(1).empty());
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadSessionChecks, kicad_10_still_uses_the_cli_netlist_source) {
    // arrange: a fake KiCad 10 server and a fake kicad-cli exporter
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-v10";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    {
        std::ofstream project_file(project_dir / "demo.kicad_pro", std::ios::out | std::ios::trunc);
        project_file << "{}";
        std::ofstream schematic_file(project_dir / "demo.kicad_sch", std::ios::out | std::ios::trunc);
        schematic_file << "(kicad_sch)";
    }
#if defined(_WIN32)
    const std::filesystem::path cli_path = project_dir / "fake-kicad-cli.bat";
    {
        std::ofstream script(cli_path, std::ios::out | std::ios::trunc);
        script << "@echo off\n";
        script << "setlocal enabledelayedexpansion\n";
        script << "set \"out=\"\n";
        script << "set \"prev=\"\n";
        script << "for %%a in (%*) do (\n";
        script << "  if \"!prev!\"==\"--output\" set \"out=%%~a\"\n";
        script << "  set \"prev=%%~a\"\n";
        script << ")\n";
        script << "echo CLI1 1 0 1> \"!out!\"\n";
        script << "echo .END>> \"!out!\"\n";
    }
#else
    const std::filesystem::path cli_path = project_dir / "fake-kicad-cli";
    {
        std::ofstream script(cli_path, std::ios::out | std::ios::trunc);
        script << "#!/bin/sh\n";
        script << "out=\"\"\n";
        script << "prev=\"\"\n";
        script << "for arg in \"$@\"; do\n";
        script << "  if [ \"$prev\" = \"--output\" ]; then out=\"$arg\"; fi\n";
        script << "  prev=\"$arg\"\n";
        script << "done\n";
        script << "printf '%s' 'CLI1 1 0 1\n.END\n' > \"$out\"\n";
    }
    std::filesystem::permissions(cli_path, std::filesystem::perms::owner_all, std::filesystem::perm_options::add, cleanup_error);
#endif
#ifdef _WIN32
    _putenv_s("KIPRJMOD", project_dir.string().c_str());
#else
    ::setenv("KIPRJMOD", project_dir.string().c_str(), 1);
#endif
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_v10.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_export = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 2) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(10);
                version_response.mutable_version()->set_full_version("10.0.0");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>()) {
                kiapi::common::commands::PathResponse path_response;
                path_response.set_path(cli_path.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(path_response);
            }
            else {
                requested_export = request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>();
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const std::string source_title = source->title();
    const auto [reloaded, content] = source->load_netlist();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 2);
    EXPECT_FALSE(requested_export);
    EXPECT_EQ(source_title, "demo.kicad_sch");
    EXPECT_TRUE(reloaded);
    EXPECT_EQ(content, "CLI1 1 0 1\n.END\n");
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadSessionChecks, nightly_10_99_selects_the_api_source) {
    // arrange: a fake server identifying itself as the 10.99 nightly series
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-nightly";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_nightly.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_binary = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 4) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(10);
                version_response.mutable_version()->set_minor(99);
                version_response.mutable_version()->set_full_version("10.99.0-nightly");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("nightly");
                document->mutable_project()->set_path(project_dir.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_UNMODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else {
                requested_binary = request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>();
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const std::string source_title = source->title();
    const std::filesystem::path working_directory = source->working_directory();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_FALSE(requested_binary);
    EXPECT_EQ(source_title, "nightly.kicad_sch");
    EXPECT_EQ(working_directory, project_dir);
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, unsupported_export_job_falls_back_to_cli) {
    // arrange: a project directory, a fake kicad-cli, and a server that rejects the export job
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-fallback-export";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    {
        std::ofstream project_file(project_dir / "demo.kicad_pro", std::ios::out | std::ios::trunc);
        project_file << "{}";
        std::ofstream schematic_file(project_dir / "demo.kicad_sch", std::ios::out | std::ios::trunc);
        schematic_file << "(kicad_sch)";
    }
#if defined(_WIN32)
    const std::filesystem::path cli_path = project_dir / "fake-kicad-cli.bat";
    {
        std::ofstream script(cli_path, std::ios::out | std::ios::trunc);
        script << "@echo off\n";
        script << "setlocal enabledelayedexpansion\n";
        script << "set \"out=\"\n";
        script << "set \"prev=\"\n";
        script << "for %%a in (%*) do (\n";
        script << "  if \"!prev!\"==\"--output\" set \"out=%%~a\"\n";
        script << "  set \"prev=%%~a\"\n";
        script << ")\n";
        script << "echo FALLBACK1 1 0 1> \"!out!\"\n";
        script << "echo .END>> \"!out!\"\n";
    }
#else
    const std::filesystem::path cli_path = project_dir / "fake-kicad-cli";
    {
        std::ofstream script(cli_path, std::ios::out | std::ios::trunc);
        script << "#!/bin/sh\n";
        script << "out=\"\"\n";
        script << "prev=\"\"\n";
        script << "for arg in \"$@\"; do\n";
        script << "  if [ \"$prev\" = \"--output\" ]; then out=\"$arg\"; fi\n";
        script << "  prev=\"$arg\"\n";
        script << "done\n";
        script << "printf '%s' 'FALLBACK1 1 0 1\n.END\n' > \"$out\"\n";
    }
    std::filesystem::permissions(cli_path, std::filesystem::perms::owner_all, std::filesystem::perm_options::add, cleanup_error);
#endif
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_fallback_export.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_binary = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 9) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("demo");
                document->mutable_project()->set_path(project_dir.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_UNMODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                response.mutable_status()->set_status(kiapi::common::AS_UNIMPLEMENTED);
                response.mutable_status()->set_error_message("export job unavailable");
            }
            else if (request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>()) {
                requested_binary = true;
                kiapi::common::commands::PathResponse path_response;
                path_response.set_path(cli_path.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(path_response);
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const auto [reloaded, content] = source->load_netlist();
    const std::string source_title = source->title();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_TRUE(requested_binary);
    EXPECT_TRUE(reloaded);
    EXPECT_EQ(content, "FALLBACK1 1 0 1\n.END\n");
    EXPECT_EQ(source_title, "demo.kicad_sch");
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, unsupported_discovery_falls_back_to_the_cli_source) {
    // arrange: a KiCad 11 server that does not implement schematic document discovery
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-fallback-discovery";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    {
        std::ofstream project_file(project_dir / "demo.kicad_pro", std::ios::out | std::ios::trunc);
        project_file << "{}";
        std::ofstream schematic_file(project_dir / "demo.kicad_sch", std::ios::out | std::ios::trunc);
        schematic_file << "(kicad_sch)";
    }
#ifdef _WIN32
    _putenv_s("KIPRJMOD", project_dir.string().c_str());
#else
    ::setenv("KIPRJMOD", project_dir.string().c_str(), 1);
#endif
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_fallback_discovery.sock";
    bool server_error = false;
    int requests = 0;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 3) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
                response.mutable_status()->set_error_message("schematic discovery unavailable");
            }
            else if (request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>()) {
                kiapi::common::commands::PathResponse path_response;
                path_response.set_path("/nonexistent/kicad-cli");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(path_response);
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    const std::string source_title = source->title();
    const std::filesystem::path working_directory = source->working_directory();
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 3);
    EXPECT_EQ(source_title, "demo.kicad_sch");
    EXPECT_EQ(working_directory, project_dir);
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, ordinary_api_error_propagates_without_cli_fallback) {
    // arrange: a fake server whose export job fails with a non-capability bad request status
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-bad-request";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_bad_request.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_binary = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 8) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_UNMODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                response.mutable_status()->set_status(kiapi::common::AS_BAD_REQUEST);
                response.mutable_status()->set_error_message("bad export parameters");
            }
            else {
                requested_binary = requested_binary || request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>();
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
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    std::optional<kiapi::common::ApiStatusCode> status;
    try {
        static_cast<void>(source->load_netlist());
    }
    catch (const KiCadApiError& error) {
        status = error.status();
    }
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_FALSE(requested_binary);
    ASSERT_TRUE(status.has_value());
    EXPECT_EQ(*status, kiapi::common::AS_BAD_REQUEST);
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, logs_version_document_sheet_variant_and_job_status) {
    // arrange: a fake server whose context and successful export should reach the log
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-logs";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_logs.sock";
    bool server_error = false;
    int requests = 0;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 8) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-logged");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                document->mutable_sheet_path()->set_path_human_readable("/child");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                variant_response.set_name("fast");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_MODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
                if (!request.message().UnpackTo(&command)) {
                    server_error = true;
                    break;
                }
                std::ofstream file(command.job_settings().output_path(), std::ios::out | std::ios::trunc);
                file << "R1 1 0 1k\n.END\n";
                file.close();
                kiapi::common::types::RunJobResponse job_response;
                job_response.set_status(kiapi::common::types::JS_SUCCESS);
                job_response.add_output_path(command.job_settings().output_path());
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(job_response);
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
    std::ostringstream log_text;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(log_text);
    auto logger = std::make_shared<spdlog::logger>("kicad_api_logs_test", sink);
    logger->set_level(spdlog::level::debug);
    const std::shared_ptr<spdlog::logger> previous_logger = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    ASSERT_TRUE(session.has_value());
    std::unique_ptr<NetlistSource> source = session->take_netlist_source();
    ASSERT_NE(source, nullptr);
    static_cast<void>(source->load_netlist());
    spdlog::set_default_logger(previous_logger);
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    const std::string logged = log_text.str();
    EXPECT_NE(logged.find("11.0.0-logged"), std::string::npos);
    EXPECT_NE(logged.find("board.kicad_sch"), std::string::npos);
    EXPECT_NE(logged.find("/child"), std::string::npos);
    EXPECT_NE(logged.find("fast"), std::string::npos);
    EXPECT_NE(logged.find("JS_SUCCESS"), std::string::npos);
    EXPECT_NE(logged.find("modified=yes"), std::string::npos);
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, failed_export_job_removes_the_temp_file) {
    // arrange: a fake server whose export job reports failure after writing a partial file
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-job-failure";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_job_failure.sock";
    bool server_error = false;
    int requests = 0;
    std::string failed_output_path;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 8) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                kiapi::common::commands::GetOpenDocumentsResponse document_response;
                auto* document = document_response.add_documents();
                document->set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
                document->mutable_project()->set_name("board");
                document->mutable_project()->set_path(project_dir.string());
                document->mutable_sheet_path()->set_path_human_readable("/child");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(document_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetCurrentVariant>()) {
                kiapi::common::commands::CurrentVariantResponse variant_response;
                variant_response.set_name("fast");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(variant_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetDocumentModifiedState>()) {
                kiapi::common::commands::GetDocumentModifiedStateResponse modified_response;
                modified_response.set_state(kiapi::common::commands::DMS_UNMODIFIED);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(modified_response);
            }
            else if (request.message().Is<kiapi::schematic::jobs::RunSchematicJobExportNetlist>()) {
                kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
                if (!request.message().UnpackTo(&command)) {
                    server_error = true;
                    break;
                }
                failed_output_path = command.job_settings().output_path();
                std::ofstream file(failed_output_path, std::ios::out | std::ios::trunc);
                file << "partial";
                file.close();
                kiapi::common::types::RunJobResponse job_response;
                job_response.set_status(kiapi::common::types::JS_ERROR);
                job_response.set_message("netlist export failed");
                job_response.add_output_path(failed_output_path);
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(job_response);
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
    std::ostringstream log_text;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(log_text);
    auto logger = std::make_shared<spdlog::logger>("kicad_api_failure_logs_test", sink);
    const std::shared_ptr<spdlog::logger> previous_logger = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    // act
    std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    std::unique_ptr<NetlistSource> source;
    std::string error_message;
    if (session.has_value()) {
        source = session->take_netlist_source();
        if (source != nullptr) {
            try {
                static_cast<void>(source->load_netlist());
                error_message = "load did not throw";
            }
            catch (const std::runtime_error& error) {
                error_message = error.what();
            }
        }
    }
    spdlog::set_default_logger(previous_logger);
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    ASSERT_TRUE(session.has_value());
    ASSERT_NE(source, nullptr);
    EXPECT_NE(error_message.find("JS_ERROR"), std::string::npos);
    EXPECT_NE(error_message.find("netlist export failed"), std::string::npos);
    std::istringstream log_stream(log_text.str());
    std::string failure_line;
    std::string logged_line;
    while (std::getline(log_stream, logged_line)) {
        // keep the failure log line so its context fields are asserted directly
        if (logged_line.find("JS_ERROR") != std::string::npos)
            failure_line = logged_line;
    }
    EXPECT_FALSE(failure_line.empty());
    EXPECT_NE(failure_line.find("board.kicad_sch"), std::string::npos);
    EXPECT_NE(failure_line.find("/child"), std::string::npos);
    EXPECT_NE(failure_line.find("fast"), std::string::npos);
    EXPECT_FALSE(failed_output_path.empty());
    EXPECT_FALSE(std::filesystem::exists(failed_output_path));
    std::filesystem::remove_all(project_dir, cleanup_error);
}

TEST(KiCadApiNetlistSourceChecks, discovery_bad_request_returns_no_session_without_cli_fallback) {
    // arrange: a KiCad 11 server that rejects schematic discovery with a bad request status
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_bad_discovery.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_binary = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 2) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(11);
                version_response.mutable_version()->set_full_version("11.0.0-test");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetOpenDocuments>()) {
                response.mutable_status()->set_status(kiapi::common::AS_BAD_REQUEST);
                response.mutable_status()->set_error_message("bad discovery request");
            }
            else {
                requested_binary = requested_binary || request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>();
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
    // act
    const std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 2);
    EXPECT_FALSE(requested_binary);
    EXPECT_FALSE(session.has_value());
}

TEST(KiCadSessionChecks, kicad_10_without_project_directory_returns_no_session) {
    // arrange: a fake KiCad 10 server and a launch without KIPRJMOD
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_v10_no_project.sock";
    bool server_error = false;
    int requests = 0;
    bool requested_binary = false;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 2) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(10);
                version_response.mutable_version()->set_full_version("10.0.0");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else {
                requested_binary = requested_binary || request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>();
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
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    // act: the first session sees KIPRJMOD unset and the second sees it empty
    const std::optional<KiCadSession> unset_session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::setenv("KIPRJMOD", "", 1);
#endif
    const std::optional<KiCadSession> empty_session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    server.join();
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    // assert: neither launch opens a session or asks for kicad-cli
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 2);
    EXPECT_FALSE(requested_binary);
    EXPECT_FALSE(unset_session.has_value());
    EXPECT_FALSE(empty_session.has_value());
}

TEST(KiCadSessionChecks, kicad_10_project_without_schematic_returns_no_session) {
    // arrange: a fake KiCad 10 server whose project directory holds no schematic
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "kicad-api-v10-empty-project";
    std::error_code cleanup_error;
    std::filesystem::remove_all(project_dir, cleanup_error);
    std::filesystem::create_directories(project_dir, cleanup_error);
#ifdef _WIN32
    _putenv_s("KIPRJMOD", project_dir.string().c_str());
#else
    ::setenv("KIPRJMOD", project_dir.string().c_str(), 1);
#endif
    const std::string url = "ipc:///tmp/xyce_studio_kicad_api_v10_no_schematic.sock";
    bool server_error = false;
    int requests = 0;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        if (nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            nng_close(socket);
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 2000);
        ready.set_value();
        while (requests < 2) {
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
            requests++;
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            if (request.message().Is<kiapi::common::commands::GetVersion>()) {
                kiapi::common::commands::GetVersionResponse version_response;
                version_response.mutable_version()->set_major(10);
                version_response.mutable_version()->set_full_version("10.0.0");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(version_response);
            }
            else if (request.message().Is<kiapi::common::commands::GetKiCadBinaryPath>()) {
                kiapi::common::commands::PathResponse path_response;
                path_response.set_path("/nonexistent/kicad-cli");
                response.mutable_status()->set_status(kiapi::common::AS_OK);
                response.mutable_message()->PackFrom(path_response);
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
    // act: constructing the CLI source fails to resolve a schematic and degrades to standalone
    const std::optional<KiCadSession> session = KiCadSession::from_connection(std::make_unique<KiCadConnection>(url, "", "test-client"));
    server.join();
    // assert
    ASSERT_FALSE(server_error);
    EXPECT_EQ(requests, 2);
    EXPECT_FALSE(session.has_value());
#ifdef _WIN32
    _putenv_s("KIPRJMOD", "");
#else
    ::unsetenv("KIPRJMOD");
#endif
    std::filesystem::remove_all(project_dir, cleanup_error);
}
