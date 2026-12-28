#include "netcode/UpnpMapper.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace client::netcode {

namespace {

#ifdef _WIN32
std::string to_lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string get_local_ip_for_host(const std::string& target_ip, int target_port) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<u_short>(target_port));
    if (inet_pton(AF_INET, target_ip.c_str(), &dst.sin_addr) != 1) {
        closesocket(s);
        return {};
    }
    if (connect(s, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) != 0) {
        closesocket(s);
        return {};
    }
    sockaddr_in local{};
    int len = sizeof(local);
    std::string result;
    if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
        char buf[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) {
            result = buf;
        }
    }
    closesocket(s);
    return result;
}

bool parse_http_url(const std::string& url, std::string& out_host, int& out_port, std::string& out_path) {
    if (url.rfind("http://", 0) != 0) return false;
    const size_t start = 7;
    const size_t slash = url.find('/', start);
    const std::string hostport = (slash == std::string::npos) ? url.substr(start) : url.substr(start, slash - start);
    out_path = (slash == std::string::npos) ? "/" : url.substr(slash);
    const size_t colon = hostport.find(':');
    if (colon != std::string::npos) {
        out_host = hostport.substr(0, colon);
        out_port = std::atoi(hostport.substr(colon + 1).c_str());
        if (out_port <= 0 || out_port > 65535) out_port = 80;
    } else {
        out_host = hostport;
        out_port = 80;
    }
    return !out_host.empty();
}

bool http_exchange(
    const std::string& host,
    int port,
    const std::string& raw_request,
    std::string& out_response,
    int timeout_ms = 2000
) {
    out_response.clear();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }
    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(res);
        return false;
    }
    DWORD tv = static_cast<DWORD>(timeout_ms);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    const bool ok_conn = (connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen)) == 0);
    freeaddrinfo(res);
    if (!ok_conn) {
        closesocket(s);
        return false;
    }

    size_t sent = 0;
    while (sent < raw_request.size()) {
        const int n = send(s, raw_request.data() + sent, static_cast<int>(raw_request.size() - sent), 0);
        if (n <= 0) {
            closesocket(s);
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    char buf[4096];
    for (;;) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out_response.append(buf, static_cast<size_t>(n));
        if (out_response.size() > 262144) break;
    }
    closesocket(s);
    return !out_response.empty();
}

bool extract_xml_control_url(const std::string& xml, std::string& out_service_type, std::string& out_ctrl_url) {
    static constexpr const char* kTypes[] = {
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:service:WANIPConnection:2",
        "urn:schemas-upnp-org:service:WANPPPConnection:1"
    };
    for (const char* st : kTypes) {
        const size_t pos = xml.find(st);
        if (pos == std::string::npos) continue;
        const size_t end_svc = xml.find("</service>", pos);
        const size_t c_start = xml.find("<controlURL>", pos);
        if (c_start == std::string::npos || (end_svc != std::string::npos && c_start > end_svc)) continue;
        const size_t c_end = xml.find("</controlURL>", c_start);
        if (c_end == std::string::npos) continue;
        out_service_type = st;
        out_ctrl_url = xml.substr(c_start + 12, c_end - (c_start + 12));
        return !out_ctrl_url.empty();
    }
    return false;
}
#endif

} // namespace

UpnpMapper::~UpnpMapper() {
    m_abort.store(true);
    if (m_thread.joinable()) {
        m_thread.join();
    }
    unmap_if_needed();
}

void UpnpMapper::start_mapping(uint16_t port, const std::string& description) {
#ifdef _WIN32
    if (m_thread.joinable()) m_thread.join();
    m_abort.store(false);
    m_thread = std::thread(&UpnpMapper::worker_main, this, port, description);
#else
    (void)port;
    (void)description;
#endif
}

void UpnpMapper::worker_main(uint16_t port, std::string description) {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;

    DWORD tv = 1200;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    sockaddr_in ssdp_addr{};
    ssdp_addr.sin_family = AF_INET;
    ssdp_addr.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &ssdp_addr.sin_addr);

    static const char kSearch[] =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 1\r\n"
        "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";

    std::string location;
    char buf[2048];
    for (int attempt = 0; attempt < 2 && location.empty() && !m_abort.load(); ++attempt) {
        sendto(s, kSearch, static_cast<int>(sizeof(kSearch) - 1), 0,
               reinterpret_cast<const sockaddr*>(&ssdp_addr), sizeof(ssdp_addr));
        const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
        if (n > 0) {
            buf[n] = '\0';
            std::string resp(buf, static_cast<size_t>(n));
            std::string lower = to_lower_copy(resp);
            const size_t lpos = lower.find("location:");
            if (lpos != std::string::npos) {
                size_t vstart = lpos + 9;
                while (vstart < resp.size() && (resp[vstart] == ' ' || resp[vstart] == '\t')) ++vstart;
                const size_t vend = resp.find_first_of("\r\n", vstart);
                location = resp.substr(vstart, (vend == std::string::npos) ? std::string::npos : (vend - vstart));
            }
        }
    }
    closesocket(s);
    if (location.empty() || m_abort.load()) return;

    std::string igd_host, igd_path;
    int igd_port = 80;
    if (!parse_http_url(location, igd_host, igd_port, igd_path)) return;

    const std::string xml_req =
        "GET " + igd_path + " HTTP/1.1\r\n"
        "Host: " + igd_host + ":" + std::to_string(igd_port) + "\r\n"
        "Connection: close\r\n\r\n";

    std::string xml_resp;
    if (!http_exchange(igd_host, igd_port, xml_req, xml_resp, 2000) || m_abort.load()) return;

    std::string svc_type, ctrl_url;
    if (!extract_xml_control_url(xml_resp, svc_type, ctrl_url)) return;

    std::string ctrl_host = igd_host;
    int ctrl_port = igd_port;
    std::string ctrl_path = ctrl_url;
    if (ctrl_url.rfind("http://", 0) == 0) {
        if (!parse_http_url(ctrl_url, ctrl_host, ctrl_port, ctrl_path)) return;
    } else if (!ctrl_path.empty() && ctrl_path[0] != '/') {
        ctrl_path.insert(ctrl_path.begin(), '/');
    }

    const std::string local_ip = get_local_ip_for_host(ctrl_host, ctrl_port);
    if (local_ip.empty() || m_abort.load()) return;

    const std::string port_str = std::to_string(port);
    const std::string soap_body =
        "<?xml version=\"1.0\"?>"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:AddPortMapping xmlns:u=\"" + svc_type + "\">"
        "<NewRemoteHost></NewRemoteHost>"
        "<NewExternalPort>" + port_str + "</NewExternalPort>"
        "<NewProtocol>UDP</NewProtocol>"
        "<NewInternalPort>" + port_str + "</NewInternalPort>"
        "<NewInternalClient>" + local_ip + "</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>"
        "<NewPortMappingDescription>" + description + "</NewPortMappingDescription>"
        "<NewLeaseDuration>3600</NewLeaseDuration>"
        "</u:AddPortMapping>"
        "</s:Body></s:Envelope>";

    const std::string soap_req =
        "POST " + ctrl_path + " HTTP/1.1\r\n"
        "Host: " + ctrl_host + ":" + std::to_string(ctrl_port) + "\r\n"
        "Content-Type: text/xml; charset=\"utf-8\"\r\n"
        "SOAPAction: \"" + svc_type + "#AddPortMapping\"\r\n"
        "Content-Length: " + std::to_string(soap_body.size()) + "\r\n"
        "Connection: close\r\n\r\n" + soap_body;

    std::string soap_resp;
    if (http_exchange(ctrl_host, ctrl_port, soap_req, soap_resp, 2500)) {
        if (soap_resp.find("200 OK") != std::string::npos) {
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_ctrl_host = ctrl_host;
                m_ctrl_port = ctrl_port;
                m_ctrl_path = ctrl_path;
                m_service_type = svc_type;
                m_mapped_port = port;
            }
            m_mapped.store(true);
            std::cout << "[UPnP] Mapped UDP " << port << " -> " << local_ip << ":" << port << '\n';
        }
    }
#else
    (void)port;
    (void)description;
#endif
}

void UpnpMapper::unmap_if_needed() {
#ifdef _WIN32
    if (!m_mapped.exchange(false)) return;
    std::string host, path, svc;
    int cport = 80;
    uint16_t mport = 0;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        host = m_ctrl_host;
        cport = m_ctrl_port;
        path = m_ctrl_path;
        svc = m_service_type;
        mport = m_mapped_port;
    }
    if (host.empty() || path.empty() || svc.empty() || mport == 0) return;

    const std::string port_str = std::to_string(mport);
    const std::string body =
        "<?xml version=\"1.0\"?>"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:DeletePortMapping xmlns:u=\"" + svc + "\">"
        "<NewRemoteHost></NewRemoteHost>"
        "<NewExternalPort>" + port_str + "</NewExternalPort>"
        "<NewProtocol>UDP</NewProtocol>"
        "</u:DeletePortMapping>"
        "</s:Body></s:Envelope>";

    const std::string req =
        "POST " + path + " HTTP/1.1\r\n"
        "Host: " + host + ":" + std::to_string(cport) + "\r\n"
        "Content-Type: text/xml; charset=\"utf-8\"\r\n"
        "SOAPAction: \"" + svc + "#DeletePortMapping\"\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "Connection: close\r\n\r\n" + body;

    std::string resp;
    http_exchange(host, cport, req, resp, 1000);
#endif
}

} // namespace client::netcode
