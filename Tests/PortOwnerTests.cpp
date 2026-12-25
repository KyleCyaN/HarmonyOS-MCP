#include "TestFramework.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "../Source/Core/PortOwner.h"

namespace HarmonyMcp {

TEST_CASE(PortOwnerOwnProcess) {
    WSADATA socketData;
    REQUIRE(WSAStartup(MAKEWORD(2, 2), &socketData) == 0);

    SOCKET listeningSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    REQUIRE(listeningSocket != INVALID_SOCKET);

    sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    REQUIRE(bind(listeningSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    REQUIRE(listen(listeningSocket, SOMAXCONN) == 0);

    sockaddr_in boundAddress;
    int boundLength = static_cast<int>(sizeof(boundAddress));
    memset(&boundAddress, 0, sizeof(boundAddress));
    REQUIRE(getsockname(listeningSocket, reinterpret_cast<sockaddr*>(&boundAddress), &boundLength) == 0);
    const uint16_t port = ntohs(boundAddress.sin_port);
    REQUIRE(port != 0);

    const PortOwner owner = FindPortOwner(port);
    CHECK(owner.found);
    CHECK_INTEGER(owner.processId, static_cast<int64_t>(GetCurrentProcessId()));
    CHECK(owner.arguments.Count() >= 1);
    if (!owner.arguments.IsEmpty()) {
        CHECK(owner.arguments[0].Contains(String("HarmonyMcpTests")));
    }

    closesocket(listeningSocket);
    const PortOwner afterClose = FindPortOwner(port);
    CHECK(!afterClose.found);
    WSACleanup();
}

}  // namespace HarmonyMcp
