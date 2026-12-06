/**
 * @file host-helpers/tests/session_arbiter_test.cpp
 * @brief Unit tests for Phase 5's state machine: roles, departures, grace periods, F4 states and Game Mode's rule.
 */
// lib includes
#include <gtest/gtest.h>

// local includes
#include "tessera/session_arbiter.h"

using namespace tessera::arbiter;

TEST(SessionArbiter, Tokens) {
  EXPECT_EQ(state_token(state_e::idle), "idle");
  EXPECT_EQ(state_token(state_e::local_user_active), "local-user-active");
  EXPECT_EQ(state_token(state_e::desktop_client_active), "desktop-client-active");
  EXPECT_EQ(state_token(state_e::game_mode_active), "game-mode-active");
  EXPECT_EQ(role_token(role_e::primary), "primary");
  EXPECT_EQ(role_token(role_e::joined), "joined");
  EXPECT_EQ(join_reason_token(join_reason_e::none), "");
  EXPECT_EQ(join_reason_token(join_reason_e::clients), "clients");
  EXPECT_EQ(join_reason_token(join_reason_e::local_user), "local-user");
}

TEST(SessionArbiter, IdleHostMakesThePrimary) {
  session_arbiter_t arbiter;
  EXPECT_EQ(arbiter.state(false), state_e::idle);
  const auto a = arbiter.arrive("a", false);
  EXPECT_EQ(a.role, role_e::primary);
  EXPECT_EQ(a.reason, join_reason_e::none);
  EXPECT_FALSE(a.returned);
  EXPECT_EQ(arbiter.state(false), state_e::desktop_client_active);
  EXPECT_EQ(arbiter.desktop_clients(), 1u);
}

TEST(SessionArbiter, LocalUserMakesAJoiner) {
  session_arbiter_t arbiter;
  EXPECT_EQ(arbiter.state(true), state_e::local_user_active);
  const auto a = arbiter.arrive("a", true);
  EXPECT_EQ(a.role, role_e::joined);
  EXPECT_EQ(a.reason, join_reason_e::local_user);

  // The local user stopping doesn't change its role
  const auto *client = arbiter.find("a");
  ASSERT_NE(client, nullptr);
  EXPECT_EQ(client->role, role_e::joined);
  EXPECT_EQ(arbiter.state(false), state_e::desktop_client_active);
}

TEST(SessionArbiter, OtherClientsMakeAJoiner) {
  session_arbiter_t arbiter;
  arbiter.arrive("a", false);
  // Clients come first: the reason is "clients" even if the local user is also active
  for (const bool local : {false, true}) {
    const auto id = local ? "c" : "b";
    const auto b = arbiter.arrive(id, local);
    EXPECT_EQ(b.role, role_e::joined);
    EXPECT_EQ(b.reason, join_reason_e::clients);
  }
  EXPECT_EQ(arbiter.desktop_clients(), 3u);
  ASSERT_EQ(arbiter.clients().size(), 3u);
  EXPECT_EQ(arbiter.clients()[0].id, "a");
  EXPECT_LT(arbiter.clients()[0].order, arbiter.clients()[1].order);
  EXPECT_LT(arbiter.clients()[1].order, arbiter.clients()[2].order);
}

TEST(SessionArbiter, RolesDontMoveWhenThePrimaryLeaves) {
  session_arbiter_t arbiter;
  arbiter.arrive("a", false);
  arbiter.arrive("b", false);
  arbiter.quit("a");
  EXPECT_EQ(arbiter.find("a"), nullptr);
  ASSERT_NE(arbiter.find("b"), nullptr);
  EXPECT_EQ(arbiter.find("b")->role, role_e::joined);

  // The next arrival still joins, because b is there
  EXPECT_EQ(arbiter.arrive("c", false).role, role_e::joined);

  // Once everyone leaves, the next arrival is the primary again
  arbiter.quit("b");
  arbiter.quit("c");
  EXPECT_EQ(arbiter.state(false), state_e::idle);
  EXPECT_EQ(arbiter.arrive("d", false).role, role_e::primary);
}

TEST(SessionArbiter, LostClientReturnsWithItsRole) {
  session_arbiter_t arbiter;
  arbiter.arrive("a", false);
  arbiter.arrive("b", false);
  arbiter.lost("a");
  ASSERT_NE(arbiter.find("a"), nullptr);
  EXPECT_TRUE(arbiter.find("a")->lost);
  // A lost client still counts: it keeps its displays
  EXPECT_EQ(arbiter.desktop_clients(), 2u);

  // b leaving doesn't make a's return a new arrival
  arbiter.quit("b");
  const auto back = arbiter.arrive("a", true);
  EXPECT_TRUE(back.returned);
  EXPECT_EQ(back.role, role_e::primary);
  EXPECT_FALSE(arbiter.find("a")->lost);

  // Its grace period ending after it returned changes nothing
  arbiter.grace_ended("a");
  EXPECT_NE(arbiter.find("a"), nullptr);
}

TEST(SessionArbiter, GraceEndRemovesTheLostClient) {
  session_arbiter_t arbiter;
  arbiter.arrive("a", false);
  arbiter.lost("a");
  arbiter.grace_ended("a");
  EXPECT_EQ(arbiter.find("a"), nullptr);
  EXPECT_EQ(arbiter.state(false), state_e::idle);

  // Arriving again after that is a new arrival
  const auto again = arbiter.arrive("a", false);
  EXPECT_FALSE(again.returned);
  EXPECT_EQ(again.role, role_e::primary);
}

TEST(SessionArbiter, UnknownIdsAreIgnored) {
  session_arbiter_t arbiter;
  arbiter.arrive("a", false);
  arbiter.quit("x");
  arbiter.lost("x");
  arbiter.grace_ended("x");
  arbiter.grace_ended("a");  // Not lost
  EXPECT_EQ(arbiter.desktop_clients(), 1u);
  EXPECT_FALSE(arbiter.find("a")->lost);
}

TEST(SessionArbiter, GameModeOnlyInIdle) {
  session_arbiter_t arbiter;
  EXPECT_FALSE(arbiter.game_mode_refusal(false).has_value());
  EXPECT_EQ(arbiter.game_mode_refusal(true), "Host in use locally");

  arbiter.arrive("a", false);
  EXPECT_EQ(arbiter.game_mode_refusal(false), "Desktop session active");
  arbiter.lost("a");
  EXPECT_EQ(arbiter.game_mode_refusal(false), "Desktop session active");
  arbiter.grace_ended("a");

  arbiter.enter_game_mode();
  EXPECT_EQ(arbiter.state(true), state_e::game_mode_active);
  EXPECT_EQ(arbiter.game_mode_refusal(false), "Game Mode is running");
  arbiter.exit_game_mode();
  EXPECT_EQ(arbiter.state(false), state_e::idle);
  EXPECT_FALSE(arbiter.game_mode_refusal(false).has_value());
}
