#pragma once
#include <sunward/sdk/host.h>
#include <sunward_extensions.h>
#include <cstring>
#include <type_traits>

namespace sunward::sdk {

// Plain, explicitly versioned in-process payloads only: fixed-width scalars
// and plain records with no pointers, handles, owning C++ objects or STL fields.
// C++17 cannot recursively check pointer members; the wire contract is the
// service author's responsibility. Never use this for unverified gameplay ABI.
template<class T>
inline constexpr bool service_payload_v =
    std::is_standard_layout_v<T> && std::is_trivially_copyable_v<T>
    && std::is_nothrow_default_constructible_v<T> && !std::is_pointer_v<T>
    && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
    && !std::is_member_pointer_v<T> && sizeof(T) <= UINT32_MAX;

class Services final {
public:
    explicit Services(Host host) noexcept : host_(host) {}

    // Register during Init. The host owns the registration, not the context.
    // The handler may throw: the host applies its existing fault policy.
    template<class Request, class Response,
        int32_t (*Handler)(void*, const Request&, Response&)>
    int32_t publish(const wchar_t* name, SunwardServiceVersionV2 version,
        void* context = nullptr) const noexcept {
        static_assert(service_payload_v<Request> && service_payload_v<Response>,
            "Service payloads must have a fixed, trivially copyable layout");
        if (!name || !version.major) return SUNWARD_INVALID_ARGUMENT;
        SunwardServicesApiV1 table{};
        const auto ready = query(table);
        if (ready != SUNWARD_OK) return ready;
        try {
            return table.register_service(host_.module_context(), name, version,
                &dispatch<Request, Response, Handler>, context);
        } catch (...) { return SUNWARD_INTERNAL_ERROR; }
    }

    // Only copy a successful, version-compatible reply into the caller's
    // output. On error the response and negotiated version are cleared.
    template<class Request, class Response>
    int32_t call(const wchar_t* name, SunwardServiceVersionV2 minimum,
        const Request& request, Response& response,
        SunwardServiceVersionV2* actual = nullptr) const noexcept {
        static_assert(service_payload_v<Request> && service_payload_v<Response>,
            "Service payloads must have a fixed, trivially copyable layout");
        Request request_copy{};
        std::memcpy(&request_copy, &request, sizeof(request_copy));
        Response reply{}, empty{};
        std::memcpy(&response, &empty, sizeof(response));
        if (actual) *actual = {};
        if (!name || !minimum.major) return SUNWARD_INVALID_ARGUMENT;
        SunwardServicesApiV1 table{};
        const auto ready = query(table);
        if (ready != SUNWARD_OK) return ready;
        SunwardServiceVersionV2 negotiated{};
        try {
            const auto result = table.call_service(host_.module_context(), name,
                minimum.major, minimum.minor, &request_copy, sizeof(request_copy),
                &reply, sizeof(reply), &negotiated);
            if (result != SUNWARD_OK) return result;
            if (negotiated.major != minimum.major || negotiated.minor < minimum.minor)
                return SUNWARD_UNSUPPORTED;
            std::memcpy(&response, &reply, sizeof(response));
            if (actual) *actual = negotiated;
            return SUNWARD_OK;
        } catch (...) { return SUNWARD_INTERNAL_ERROR; }
    }

private:
    Host host_;
    int32_t query(SunwardServicesApiV1& table) const noexcept {
        const auto ready = host_.status();
        if (ready != SUNWARD_OK) return ready;
        if (!host_.supports(SUNWARD_CAP_SERVICES_V2)) return SUNWARD_UNSUPPORTED;
        const auto result = host_.query_api(SUNWARD_SERVICES_API_NAME, 1, 0, table);
        if (result != SUNWARD_OK) return result;
        if (table.header.size < sizeof(table) || table.header.major != 1
            || !table.register_service || !table.call_service)
            return SUNWARD_UNSUPPORTED;
        return SUNWARD_OK;
    }

    template<class Request, class Response,
        int32_t (*Handler)(void*, const Request&, Response&)>
    static int32_t __cdecl dispatch(void* context, const void* request,
        uint32_t request_size, void* response, uint32_t response_size) {
        // memcpy also handles unaligned incoming wire buffers.
        if (!request || !response || request_size != sizeof(Request)
            || response_size != sizeof(Response)) return SUNWARD_INVALID_ARGUMENT;
        Request input{};
        Response output{};
        std::memcpy(&input, request, sizeof(input));
        const auto result = Handler(context, input, output);
        if (result == SUNWARD_OK) std::memcpy(response, &output, sizeof(output));
        return result;
    }
};
} // namespace sunward::sdk
