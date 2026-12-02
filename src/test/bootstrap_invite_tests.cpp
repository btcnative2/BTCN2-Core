// Copyright (c) 2026 The BTC Native2 developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <node/bootstrap_invite.h>

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(bootstrap_invite_tests)

BOOST_AUTO_TEST_CASE(roundtrip_and_policy)
{
    node::BootstrapInvite invite{
        .network = "BTCN2-mainnet",
        .genesis = "0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb",
        .endpoints = {"8.8.8.8:19432", "Example.COM:19432"},
        .created_at = 100,
        .expires_at = 200,
    };
    const std::string encoded{node::EncodeBootstrapInvite(invite, /*allow_private=*/false)};
    const auto decoded{node::DecodeBootstrapInvite(encoded, invite.network, invite.genesis, false, 150)};
    BOOST_CHECK_EQUAL(decoded.endpoints.at(0), "8.8.8.8:19432");
    BOOST_CHECK_EQUAL(decoded.endpoints.at(1), "example.com:19432");
    BOOST_CHECK_THROW(node::DecodeBootstrapInvite(encoded, "BTCN2-regtest", invite.genesis, false, 150), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeBootstrapInvite(encoded, invite.network, std::string(64, '1'), false, 150), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeBootstrapInvite(encoded, invite.network, invite.genesis, false, 201), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(rejects_private_duplicate_and_malformed)
{
    node::BootstrapInvite invite{
        .network = "BTCN2-mainnet",
        .genesis = std::string(64, '0'),
        .endpoints = {"127.0.0.1:19432"},
    };
    BOOST_CHECK_THROW(node::EncodeBootstrapInvite(invite, /*allow_private=*/false), std::runtime_error);
    BOOST_CHECK_NO_THROW(node::EncodeBootstrapInvite(invite, /*allow_private=*/true));

    invite.endpoints = {"224.0.0.1:19432"};
    BOOST_CHECK_THROW(node::EncodeBootstrapInvite(invite, /*allow_private=*/true), std::runtime_error);
    invite.endpoints = {"[ff02::1]:19432"};
    BOOST_CHECK_THROW(node::EncodeBootstrapInvite(invite, /*allow_private=*/true), std::runtime_error);

    invite.endpoints = {"8.8.8.8:19432", "8.8.8.8:19432"};
    BOOST_CHECK_THROW(node::EncodeBootstrapInvite(invite, false), std::runtime_error);
    invite.endpoints = {"8.8.8.8"};
    BOOST_CHECK_THROW(node::EncodeBootstrapInvite(invite, false), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeBootstrapInvite("not-an-invite", invite.network, invite.genesis, false, 0), std::runtime_error);
    BOOST_CHECK_THROW(node::DecodeBootstrapInvite("btcn2-bootstrap-v1:" + std::string(6000, 'A'), invite.network, invite.genesis, false, 0), std::runtime_error);
}

BOOST_AUTO_TEST_SUITE_END()
