// ReconX — Minecraft, Minecraft server, Discord ID and breach modules (recon.cpp).
#pragma once
#include "modules.hpp"

namespace mod {
ResultPtr minecraft(const std::string&, const Opt&);   // Mojang: UUID, skin, cape, name history
ResultPtr mcserver(const std::string&, const Opt&);    // server list ping + mcsrvstat: MOTD, logo, anticheat
ResultPtr discord(const std::string&, const Opt&);     // snowflake, profile, badges; invites
ResultPtr breaches(const std::string&, const Opt&);    // XposedOrNot + HIBP: which breaches; passwords by k-anonymity
const json& breach_catalog();
ResultPtr tiktok(const std::string&, const Opt&);      // public profile: followers, likes, created, ID, privacy
ResultPtr roblox(const std::string&, const Opt&);      // users/friends/groups APIs, old names
ResultPtr steam(const std::string&, const Opt&);       // community XML: IDs, bans, games
ResultPtr fivem(const std::string&, const Opt&);       // Cfx.re forum account or server join code
ResultPtr facebook(const std::string&, const Opt&);    // profile link and searches (Facebook needs sign-in)
json tiktok_api(const std::map<std::string, std::string>& q);   // the app's TikTok comment finder
ResultPtr subdomains(const std::string&, const Opt&);   // certificate logs + passive DNS, live check, takeover hints
ResultPtr github_deep(const std::string&, const Opt&);  // GitHub account: commit identities, time zone, keys
ResultPtr fediverse(const std::string&, const Opt&);    // Bluesky DID history + Mastodon/ActivityPub accounts
ResultPtr platforms(const std::string&, const Opt&);   // "tiktok:name" etc.                          // every public breach, newest first (cached)
}  // namespace mod
