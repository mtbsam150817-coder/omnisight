// ReconX — Minecraft, Minecraft server, Discord ID and breach modules (recon.cpp).
#pragma once
#include "modules.hpp"

namespace mod {
ResultPtr minecraft(const std::string&, const Opt&);   // Mojang: UUID, skin, cape, name history
ResultPtr mcserver(const std::string&, const Opt&);    // server list ping + mcsrvstat: MOTD, logo, anticheat
ResultPtr discord(const std::string&, const Opt&);     // snowflake, profile, badges; invites
ResultPtr breaches(const std::string&, const Opt&);    // XposedOrNot + HIBP: which breaches; passwords by k-anonymity
const json& breach_catalog();                          // every public breach, newest first (cached)
}  // namespace mod
