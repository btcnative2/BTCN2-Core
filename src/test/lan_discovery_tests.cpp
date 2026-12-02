// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <node/lan_discovery.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(lan_discovery_tests)

BOOST_AUTO_TEST_CASE(roundtrip_and_network_binding)
{
    node::LanAnnouncement announcement{
        .network = "BTCN2-regtest",
        .genesis = std::string(64, '1'),
        .p2p_port = 30582,
        .nonce = std::string(32, 'a'),
    };
    const std::string payload{node::EncodeLanAnnouncement(announcement)};
    const auto decoded{node::DecodeLanAnnouncement(payload, announcement.network, announcement.genesis)};
    BOOST_CHECK_EQUAL(decoded.p2p_port, announcement.p2p_port);
    BOOST_CHECK_EQUAL(decoded.nonce, announcement.nonce);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement(payload, "BTCN2-mainnet", announcement.genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement(payload, announcement.network, std::string(64, '2')), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(rejects_malformed_payloads)
{
    const std::string genesis(64, '1');
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement("{}", "BTCN2-regtest", genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement(std::string(513, 'x'), "BTCN2-regtest", genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement("{\"version\":1,\"network\":\"BTCN2-regtest\",\"genesis\":\"" + genesis + "\",\"p2p_port\":0,\"nonce\":\"" + std::string(32, 'a') + "\"}", "BTCN2-regtest", genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement("{\"version\":2,\"network\":\"BTCN2-regtest\",\"genesis\":\"" + genesis + "\",\"p2p_port\":30582,\"nonce\":\"" + std::string(32, 'a') + "\"}", "BTCN2-regtest", genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement("{\"version\":1,\"network\":\"BTCN2-regtest\",\"genesis\":\"" + genesis + "\",\"p2p_port\":30582,\"nonce\":\"short\"}", "BTCN2-regtest", genesis), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeLanAnnouncement("{\"version\":1,\"network\":\"BTCN2-regtest\",\"genesis\":\"" + genesis + "\",\"p2p_port\":30582,\"nonce\":\"" + std::string(32, 'a') + "\",\"extra\":true}", "BTCN2-regtest", genesis), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(rate_limits_each_source_independent_of_advertised_port)
{
    node::LanAnnouncementRateLimiter limiter;
    BOOST_CHECK(limiter.Accept("192.168.1.10", 100));
    BOOST_CHECK(!limiter.Accept("192.168.1.10", 101));
    BOOST_CHECK(limiter.Accept("192.168.1.11", 101));
    BOOST_CHECK(limiter.Accept("192.168.1.10", 110));
}

BOOST_AUTO_TEST_SUITE_END()
