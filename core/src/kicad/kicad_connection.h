#pragma once

#include <memory>
#include <stdexcept>
#include <string>

#include <nng/nng.h>

#include "common/envelope.pb.h"
#include "common/types/base_types.pb.h"

// error raised when a KiCad API request returns a non-OK status code
class KiCadApiError : public std::runtime_error
{
public:
    KiCadApiError(kiapi::common::ApiStatusCode status, const std::string& message);

    [[nodiscard]] kiapi::common::ApiStatusCode status() const noexcept;

private:
    kiapi::common::ApiStatusCode m_status;
};

// client for the KiCad API server over an NNG REQ/REP connection
class KiCadConnection
{
public:
    KiCadConnection(std::string socket_url, std::string token, std::string client_name);

    ~KiCadConnection();

    KiCadConnection(const KiCadConnection&) = delete;

    KiCadConnection& operator=(const KiCadConnection&) = delete;

    KiCadConnection(KiCadConnection&& other) noexcept;

    KiCadConnection& operator=(KiCadConnection&& other) noexcept;

    // true when the KiCad plugin environment variables are set
    [[nodiscard]] static bool is_kicad_mode();

    // connect using the KICAD_API_SOCKET and KICAD_API_TOKEN environment variables
    [[nodiscard]] static std::unique_ptr<KiCadConnection> from_environment();

    // send a command and return its typed response payload
    template <typename Response, typename Command>
    [[nodiscard]] Response request(const Command& command) {
        Response response;
        exchange(command, &response);
        return response;
    }

    // send a command that returns no payload
    template <typename Command>
    void request(const Command& command) {
        exchange(command, nullptr);
    }

    // resolve the full path to a KiCad binary, such as kicad-cli
    [[nodiscard]] std::string get_kicad_binary_path(const std::string& binary_name);

    // query the running KiCad version as a string
    [[nodiscard]] std::string get_version();

    // query the running KiCad version fields
    [[nodiscard]] kiapi::common::types::KiCadVersion get_version_info();

    // verify the connection to the KiCad API server
    void ping();

private:
    // send a command and unpack the response payload into response
    void exchange(const google::protobuf::Message& command, google::protobuf::Message* response);

    nng_socket m_socket;
    bool m_open = false;
    std::string m_token;
    std::string m_client_name;
};
