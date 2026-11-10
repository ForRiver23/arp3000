#include "arp/netbus/net_bus.h"
#include "arp/core/cli.h"

#include <cstdio>

namespace {

int g_failures = 0;

void expect(bool cond, const char* text) {
    if (!cond) {
        std::fprintf(stderr, "FAIL %s\n", text);
        ++g_failures;
    }
}

void registerBusiness(arp::netbus::NetBus* bus) {
    using namespace arp::netbus;
    expect(bus->registerProcess(QString::fromLatin1("rtdb"), kBusManagement), "reg rtdb mng");
    expect(bus->registerProcess(QString::fromLatin1("calc"), kBusManagement), "reg calc mng");
    expect(bus->registerProcess(QString::fromLatin1("rtdb"), kBusTcp), "reg rtdb tcp");
    expect(bus->registerProcess(QString::fromLatin1("calc"), kBusTcp), "reg calc tcp");
    expect(bus->registerProcess(QString::fromLatin1("rtdb"), kBusUdp), "reg rtdb udp");
    expect(bus->registerProcess(QString::fromLatin1("calc"), kBusUdp), "reg calc udp");
}

void expectRole(const arp::netbus::DualNetStatus& state, int host, int mainStatus) {
    expect(state.roleSet, "role set");
    expect(state.hostSlaveProp == host, "HOSTSLAVEPROP unchanged");
    expect(state.mainSlaveStatus == mainStatus, "MAINSLAVESTATUS unchanged");
    expect(state.bDoubleNet == 1 && state.doubleNet == 1, "dual flags stay on");
    expect(state.netMode == arp::netbus::kNetModeDual, "NETMODE stays dual");
}

void failOneSide(arp::netbus::NetPlane failed) {
    using namespace arp::netbus;
    NetBus bus;
    registerBusiness(&bus);
    bus.setStandbyRole(2, 3);
    const NodeEndpoint endpoint = NodeEndpoint::fieldNamePlaceholder();
    const QByteArray inflight("inflight");

    expect(bus.send(QString::fromLatin1("rtdb"),
                    QString::fromLatin1("calc"),
                    kBusTcp,
                    endpoint,
                    inflight),
           "queue inflight");
    expect(bus.pending(kBusTcp, kNetA, QString::fromLatin1("calc")) == 1, "inflight on A");
    expect(bus.pending(kBusTcp, kNetB, QString::fromLatin1("calc")) == 1, "inflight on B");
    expect(bus.status().aChannelUsing == 1 && bus.status().bChannelUsing == 1, "both channels used");

    expect(bus.failNet(failed), "fail one side");
    expect(bus.linkUp(kBusTcp), "tcp link stays");
    expect(bus.linkUp(kBusUdp), "udp link stays");
    expect(bus.roleAgreesWithDualNet(), "role agrees after failover");

    const DualNetStatus state = bus.status();
    expectRole(state, 2, 3);
    const NetPlane live = (failed == kNetA) ? kNetB : kNetA;
    if (failed == kNetA) {
        expect(state.card1Status == 0 && state.card1YxValue == 0 && state.aNetYxValue == 0, "A card down");
        expect(state.card2Status == 1 && state.card2YxValue == 1 && state.bNetYxValue == 1, "B card up");
        expect(state.aChannelUsing == 0 && state.bChannelUsing == 1, "occupancy flipped to B");
        expect(!bus.planeUp(kBusTcp, kNetA) && bus.planeUp(kBusTcp, kNetB), "tcp uses B");
        expect(!bus.planeUp(kBusUdp, kNetA) && bus.planeUp(kBusUdp, kNetB), "udp uses B");
    } else {
        expect(state.card2Status == 0 && state.card2YxValue == 0 && state.bNetYxValue == 0, "B card down");
        expect(state.card1Status == 1 && state.card1YxValue == 1 && state.aNetYxValue == 1, "A card up");
        expect(state.bChannelUsing == 0 && state.aChannelUsing == 1, "occupancy flipped to A");
        expect(bus.planeUp(kBusTcp, kNetA) && !bus.planeUp(kBusTcp, kNetB), "tcp uses A");
        expect(bus.planeUp(kBusUdp, kNetA) && !bus.planeUp(kBusUdp, kNetB), "udp uses A");
    }

    Message message;
    expect(bus.receive(QString::fromLatin1("calc"), kBusTcp, &message), "inflight still received");
    expect(message.payload == inflight, "inflight payload");
    expect(message.plane == live, "inflight on live plane");
    if (live == kNetB) {
        expect(message.addressField == QLatin1String("NODEIP2"), "live node field B");
        expect(message.portAddressField == QLatin1String("PARANETADDRB"), "live port field B");
        expect(message.unitAddressField == QLatin1String("IPB"), "live unit field B");
    } else {
        expect(message.addressField == QLatin1String("NODEIP1"), "live node field A");
        expect(message.portAddressField == QLatin1String("PARANETADDR"), "live port field A");
        expect(message.unitAddressField == QLatin1String("IPA"), "live unit field A");
    }

    const QByteArray after("after");
    expect(bus.send(QString::fromLatin1("rtdb"),
                    QString::fromLatin1("calc"),
                    kBusUdp,
                    endpoint,
                    after),
           "send after failover");
    expect(bus.pending(kBusUdp, failed, QString::fromLatin1("calc")) == 0, "dead plane idle");
    expect(bus.pending(kBusUdp, live, QString::fromLatin1("calc")) == 1, "live plane queued");
    expect(bus.receive(QString::fromLatin1("calc"), kBusUdp, &message), "receive after failover");
    expect(message.payload == after && message.plane == live, "after on live plane");
    expect(bus.status().hostSlaveProp == 2 && bus.status().mainSlaveStatus == 3, "role still");
    expect(bus.roleAgreesWithDualNet(), "still agrees");
}

void bothSidesDown() {
    using namespace arp::netbus;
    NetBus bus;
    registerBusiness(&bus);
    bus.setStandbyRole(4, 5);
    expect(bus.failNet(kNetA), "fail A");
    expect(bus.failNet(kNetB), "fail B");
    expect(!bus.linkUp(kBusTcp), "tcp down");
    expect(!bus.send(QString::fromLatin1("rtdb"),
                     QString::fromLatin1("calc"),
                     kBusTcp,
                     NodeEndpoint::fieldNamePlaceholder(),
                     QByteArray("x")),
           "no plane rejects send");
    expect(bus.status().hostSlaveProp == 4 && bus.status().mainSlaveStatus == 5, "role kept while down");
    expect(bus.status().aChannelUsing == 0 && bus.status().bChannelUsing == 0, "neither channel used");
    expect(bus.roleAgreesWithDualNet(), "agrees while down");
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::Cli cli("arp_netbus_dual_net_check", "用法：arp_netbus_dual_net_check [选项]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    failOneSide(arp::netbus::kNetA);
    failOneSide(arp::netbus::kNetB);
    bothSidesDown();
    if (g_failures != 0) {
        std::fprintf(stderr, "smoke_dual_net %d failures\n", g_failures);
        return 1;
    }
    std::printf("smoke_dual_net ok\n");
    return 0;
}
