#include "TestFramework.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "../Source/Core/PortOwner.h"
#include "FakePortOwner.h"

namespace HarmonyMcp {

namespace {

uint64_t creationStamp = 1;

PortOwner ReusedPid(uint16_t port) {
    PortOwner owner = FakeLocalPortOwner(port);
    owner.created = creationStamp;
    return owner;
}

PortOwner EmulatorOwner(uint16_t port) {
    PortOwner owner;
    owner.found = true;
    owner.processId = 42;
    owner.arguments.Push(port == 15438 ? "Other.exe" : "Emulator.exe");
    owner.arguments.Push("-start");
    owner.arguments.Push("Computer");
    owner.arguments.Push("-instancePath");
    owner.arguments.Push("D:\\Instances\\Other");
    owner.arguments.Push("-imageRoot");
    owner.arguments.Push("Phone");
    owner.arguments.Push("-hdcport");
    owner.arguments.Push(String::FromInteger(port == 15437 ? 15436 : port));
    if (port == 15439) {
        owner.arguments.Push("-start");
        owner.arguments.Push("Other");
    }
    return owner;
}

}  // namespace

TEST_CASE(LocalDeviceIdentityRejectsReusedProcessAndPreservesRemoteDevices) {
    LocalDeviceIdentity identity;
    String problem;
    CHECK(!identity.Verify(problem));
    creationStamp = 1;
    REQUIRE(identity.Capture("127.0.0.1:15436", problem, ReusedPid));
    const LocalDeviceIdentity snapshot = identity;
    CHECK(snapshot.Verify(problem));
    ++creationStamp;
    CHECK(!snapshot.Verify(problem));
    CHECK(!identity.Capture("127.0.0.1:015436", problem, ReusedPid));
    CHECK(!identity.Verify(problem));
    REQUIRE(identity.Capture("USBSerial", problem, ReusedPid));
    CHECK(identity.Verify(problem));
    REQUIRE(identity.Capture("192.168.1.3:5555", problem, ReusedPid));
    ++creationStamp;
    CHECK(identity.Verify(problem));
}

TEST_CASE(PortOwnerRequiresExplicitUniqueInstance) {
    CHECK(IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15436", "Computer"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15436", "Other"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15436", "Phone"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15437", "Computer"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15438", "Computer"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.1:15439", "Computer"));
    CHECK(!IsDeviceOfEmulator(EmulatorOwner, "127.0.0.2:15436", "Computer"));
}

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
    LocalDeviceIdentity identity;
    String problem;
    CHECK(identity.Capture(String("127.0.0.1:") + String::FromInteger(port), problem));
    CHECK(identity.Verify(problem));
    CHECK(owner.executable.Contains("HarmonyMcpTests"));
    CHECK_INTEGER(LoopbackListenerPid(port), GetCurrentProcessId());
    CHECK_INTEGER(owner.processId, static_cast<int64_t>(GetCurrentProcessId()));
    CHECK(owner.arguments.Count() >= 1);
    if (!owner.arguments.IsEmpty()) {
        CHECK(owner.arguments[0].Contains(String("HarmonyMcpTests")));
    }

    closesocket(listeningSocket);
    CHECK(!identity.Verify(problem));
    const PortOwner afterClose = FindPortOwner(port);
    CHECK(!afterClose.found);
    WSACleanup();
}

}  // namespace HarmonyMcp
