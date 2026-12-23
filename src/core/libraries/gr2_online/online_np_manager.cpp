// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include "common/logging/log.h"
#include "common/singleton.h"
#include "core/libraries/error_codes.h"
#include "core/libraries/gr2_online/online_host.h"
#include "core/libraries/gr2_online/online_np_manager.h"
#include "core/libraries/libs.h"
#include "core/libraries/np/np_error.h"
#include "core/libraries/np/np_manager.h"
#include "core/linker.h"
#include "core/recompiled/recompiled.h"

// The emulator's library defines these; its header does not declare them.
namespace Libraries::Np::NpManager {
s32 PS4_SYSV_ABI sceNpGetUserIdByOnlineId(const OrbisNpOnlineId* online_id,
                                          Libraries::UserService::OrbisUserServiceUserId* user_id);
s32 PS4_SYSV_ABI sceNpGetAccountId(OrbisNpOnlineId* online_id, u64* account_id);
s32 PS4_SYSV_ABI sceNpGetAccountCountry(OrbisNpOnlineId* online_id,
                                        OrbisNpCountryCode* country_code);
s32 PS4_SYSV_ABI sceNpGetAccountLanguage(s32 req_id, OrbisNpOnlineId* online_id,
                                         OrbisNpLanguageCode* language);
} // namespace Libraries::Np::NpManager

namespace Libraries::Gr2Online::NpManager {

using Np::OrbisNpId;
using Np::OrbisNpOnlineId;
using Np::NpManager::OrbisNpCountryCode;
using Np::NpManager::OrbisNpLanguageCode;
using Np::NpManager::OrbisNpReachabilityState;
using Np::NpManager::OrbisNpReachabilityStateCallback;
using Np::NpManager::OrbisNpState;
using Np::NpManager::OrbisNpStateCallbackForNpToolkit;
using UserService::OrbisUserServiceUserId;

namespace {

// The game's toolkit registers one state callback and the game one reachability callback, and both
// wait to be told the state. The emulator's library tells only changes, and only the callbacks
// registered by then. Here a callback is owed the state once it registers and after every change.
std::mutex mutex;
OrbisNpStateCallbackForNpToolkit state_cb{};
void* state_userdata{};
bool state_owed{};
OrbisNpReachabilityStateCallback reach_cb{};
void* reach_userdata{};
bool reach_owed{};

void OweState() {
    std::scoped_lock lk{mutex};
    state_owed = true;
    reach_owed = true;
}

void Deliver() {
    OrbisNpStateCallbackForNpToolkit state_func{};
    void* state_arg{};
    OrbisNpReachabilityStateCallback reach_func{};
    void* reach_arg{};
    {
        std::scoped_lock lk{mutex};
        if (state_cb && state_owed) {
            state_owed = false;
            state_func = state_cb;
            state_arg = state_userdata;
        }
        if (reach_cb && reach_owed) {
            reach_owed = false;
            reach_func = reach_cb;
            reach_arg = reach_userdata;
        }
    }
    if (!state_func && !reach_func) {
        return;
    }
    // Called with the lock released: a callback may register or unregister.
    const s32 user_id = Host::UserId();
    const bool signed_in = Host::SignedIn();
    if (state_func) {
        LOG_INFO(Lib_NpManager, "Gravity Rush 2: toolkit is told {}",
                 signed_in ? "SignedIn" : "SignedOut");
        Core::Recompiled::Call(state_func, user_id,
                               signed_in ? OrbisNpState::SignedIn : OrbisNpState::SignedOut,
                               state_arg);
    }
    // The toolkit waits for both: signed in alone does not start it.
    if (reach_func) {
        Core::Recompiled::Call(reach_func, user_id,
                               signed_in ? OrbisNpReachabilityState::Reachable
                                         : OrbisNpReachabilityState::Unavailable,
                               reach_arg);
    }
}

} // Anonymous namespace

s32 PS4_SYSV_ABI sceNpRegisterStateCallbackForToolkit(OrbisNpStateCallbackForNpToolkit callback,
                                                      void* userdata) {
    std::scoped_lock lk{mutex};
    state_cb = callback;
    state_userdata = userdata;
    state_owed = true;
    return ORBIS_OK;
}

s32 PS4_SYSV_ABI sceNpUnregisterStateCallbackForToolkit() {
    std::scoped_lock lk{mutex};
    if (!state_cb) {
        return ORBIS_NP_ERROR_CALLBACK_NOT_REGISTERED;
    }
    state_cb = nullptr;
    state_userdata = nullptr;
    return ORBIS_OK;
}

s32 PS4_SYSV_ABI sceNpRegisterNpReachabilityStateCallback(OrbisNpReachabilityStateCallback callback,
                                                          void* userdata) {
    if (!callback) {
        return ORBIS_NP_ERROR_INVALID_ARGUMENT;
    }
    std::scoped_lock lk{mutex};
    reach_cb = callback;
    reach_userdata = userdata;
    reach_owed = true;
    return ORBIS_OK;
}

s32 PS4_SYSV_ABI sceNpUnregisterNpReachabilityStateCallback() {
    std::scoped_lock lk{mutex};
    if (!reach_cb) {
        return ORBIS_NP_ERROR_CALLBACK_NOT_REGISTERED;
    }
    reach_cb = nullptr;
    reach_userdata = nullptr;
    return ORBIS_OK;
}

// Both pumps, sceNpCheckCallback and sceNpCheckCallbackForLib, run the callbacks on the calling
// thread. The emulator's own pump never runs for this game, so nothing it delivers arrives.
s32 PS4_SYSV_ABI sceNpCheckCallback() {
    Deliver();
    return ORBIS_OK;
}

// The game reads the name from these two without looking at the result and puts it on ghosts,
// photos and score rows, so the name is written even when the answer is "signed out".
s32 PS4_SYSV_ABI sceNpGetNpId(OrbisUserServiceUserId user_id, OrbisNpId* np_id) {
    const s32 ret = Np::NpManager::sceNpGetNpId(user_id, np_id);
    if (ret != ORBIS_OK && np_id) {
        *np_id = {};
        const std::string name = Host::PlayerName();
        std::strncpy(np_id->handle.data, name.c_str(), sizeof(np_id->handle.data));
    }
    return ret;
}

s32 PS4_SYSV_ABI sceNpGetOnlineId(OrbisUserServiceUserId user_id, OrbisNpOnlineId* online_id) {
    const s32 ret = Np::NpManager::sceNpGetOnlineId(user_id, online_id);
    if (ret != ORBIS_OK && online_id) {
        *online_id = {};
        const std::string name = Host::PlayerName();
        std::strncpy(online_id->data, name.c_str(), sizeof(online_id->data));
    }
    return ret;
}

// The login request and the photo report pass an Online ID field that holds no name to the four
// functions below, and give up when one fails. An Online ID shadNet does not know is replaced by
// player 1's, and the emulator's library answers for it.
OrbisNpOnlineId* Known(OrbisNpOnlineId* online_id, OrbisNpOnlineId& own) {
    OrbisUserServiceUserId user_id{};
    if (!online_id || Np::NpManager::sceNpGetUserIdByOnlineId(online_id, &user_id) == ORBIS_OK ||
        Np::NpManager::sceNpGetOnlineId(Host::UserId(), &own) != ORBIS_OK) {
        return online_id;
    }
    LOG_INFO(Lib_NpManager, "Gravity Rush 2: an Online ID unknown to shadNet is taken as '{}'",
             own.data);
    return &own;
}

s32 PS4_SYSV_ABI sceNpGetUserIdByOnlineId(OrbisNpOnlineId* online_id,
                                          OrbisUserServiceUserId* user_id) {
    OrbisNpOnlineId own{};
    return Np::NpManager::sceNpGetUserIdByOnlineId(Known(online_id, own), user_id);
}

s32 PS4_SYSV_ABI sceNpGetAccountId(OrbisNpOnlineId* online_id, u64* account_id) {
    OrbisNpOnlineId own{};
    return Np::NpManager::sceNpGetAccountId(Known(online_id, own), account_id);
}

s32 PS4_SYSV_ABI sceNpGetAccountCountry(OrbisNpOnlineId* online_id,
                                        OrbisNpCountryCode* country_code) {
    OrbisNpOnlineId own{};
    return Np::NpManager::sceNpGetAccountCountry(Known(online_id, own), country_code);
}

s32 PS4_SYSV_ABI sceNpGetAccountLanguage(s32 req_id, OrbisNpOnlineId* online_id,
                                         OrbisNpLanguageCode* language) {
    OrbisNpOnlineId own{};
    return Np::NpManager::sceNpGetAccountLanguage(req_id, Known(online_id, own), language);
}

// UserProfile::Interface::getAvatarUrl of the game's toolkit, which never completes here. This one
// answers at once with the avatar's address on the game's server, laid out as the toolkit's
// Future<string>: the state at +0x18 (0 is done) and the string at +0x230, with its text pointer at
// +0x08, length at +0x18 and capacity at +0x20. The address is longer than the 15 bytes a string
// holds in place, so the text comes from the toolkit's own allocator, which also frees it.
constexpr u64 FutureState = 0x18;
constexpr u64 FutureString = 0x230;
constexpr u64 ToolkitAllocator = 0xb0258;

// Found once and kept: the module list is not walked again while the game loads more modules.
static u64 ToolkitBase() {
    static std::atomic<u64> found{};
    if (const u64 base = found) {
        return base;
    }
    const auto* linker = Common::Singleton<Core::Linker>::Instance();
    for (s32 i = 0; const auto* module = linker->GetModule(i); ++i) {
        if (module->name.contains("libSceNpToolkit")) {
            found = module->GetBaseAddress();
            return found;
        }
    }
    return 0;
}

static bool IsOnlineId(const char* text) {
    if (!text) {
        return false;
    }
    for (s32 i = 0; i <= Np::ORBIS_NP_ONLINEID_MAX_LENGTH; ++i) {
        const u8 c = static_cast<u8>(text[i]);
        if (c == 0) {
            return i > 0;
        }
        if (c < 0x21 || c > 0x7e) {
            return false;
        }
    }
    return false;
}

s32 PS4_SYSV_ABI GetAvatarUrl(u8* future, const u8* request, bool async) {
    if (!future) {
        return ORBIS_NP_ERROR_INVALID_ARGUMENT;
    }
    // The request names the player at +0x30. Without an Online ID there, it is the player's own.
    const char* target = request ? *reinterpret_cast<const char* const*>(request + 0x30) : nullptr;
    const std::string who = IsOnlineId(target)
                                ? std::string{target}
                                : Host::PlayerName().substr(0, Np::ORBIS_NP_ONLINEID_MAX_LENGTH);
    // The HTTP library sends every address to the server of the game, whatever host it names.
    const std::string url = "http://gr2.local:8443/avatar.png?u=" + who;

    using Alloc = PS4_SYSV_ABI void* (*)(void* self, u64 size);
    const u64 base = ToolkitBase();
    void* allocator = base ? *reinterpret_cast<void**>(base + ToolkitAllocator) : nullptr;
    if (!allocator) {
        LOG_ERROR(Lib_NpManager, "No toolkit allocator, avatar of {} stays empty", who);
        return ORBIS_NP_ERROR_INVALID_ARGUMENT;
    }
    const auto alloc = reinterpret_cast<Alloc>((*reinterpret_cast<void***>(allocator))[0]);
    char* text = static_cast<char*>(Core::Recompiled::Call(alloc, allocator, url.size() + 1));
    if (!text) {
        return ORBIS_NP_ERROR_INVALID_ARGUMENT;
    }
    std::memcpy(text, url.c_str(), url.size() + 1);

    u8* str = future + FutureString;
    *reinterpret_cast<char**>(str + 0x08) = text;
    *reinterpret_cast<u64*>(str + 0x18) = url.size();
    *reinterpret_cast<u64*>(str + 0x20) = url.size();
    *reinterpret_cast<volatile s32*>(future + FutureState) = 0;
    return ORBIS_OK;
}

void RegisterLib(Core::Loader::SymbolsResolver* sym) {
    Host::OnSignInChange([](s32 user_id, bool) {
        if (user_id == Host::UserId()) {
            OweState();
        }
    });

    LIB_FUNCTION("p-o74CnoNzY", "libSceNpManager", 1, "libSceNpManager", sceNpGetNpId);
    LIB_FUNCTION("XDncXQIJUSk", "libSceNpManager", 1, "libSceNpManager", sceNpGetOnlineId);
    LIB_FUNCTION("F6E4ycq9Dbg", "libSceNpManager", 1, "libSceNpManager", sceNpGetUserIdByOnlineId);
    LIB_FUNCTION("a8R9-75u4iM", "libSceNpManager", 1, "libSceNpManager", sceNpGetAccountId);
    LIB_FUNCTION("a8R9-75u4iM", "libSceNpManagerCompat", 1, "libSceNpManager", sceNpGetAccountId);
    LIB_FUNCTION("Ghz9iWDUtC4", "libSceNpManager", 1, "libSceNpManager", sceNpGetAccountCountry);
    LIB_FUNCTION("KZ1Mj9yEGYc", "libSceNpManager", 1, "libSceNpManager", sceNpGetAccountLanguage);
    LIB_FUNCTION("3Zl8BePTh9Y", "libSceNpManager", 1, "libSceNpManager", sceNpCheckCallback);
    LIB_FUNCTION("JELHf4xPufo", "libSceNpManager", 1, "libSceNpManager", sceNpCheckCallback);
    LIB_FUNCTION("hw5KNqAAels", "libSceNpManager", 1, "libSceNpManager",
                 sceNpRegisterNpReachabilityStateCallback);
    LIB_FUNCTION("cRILAEvn+9M", "libSceNpManager", 1, "libSceNpManager",
                 sceNpUnregisterNpReachabilityStateCallback);
    LIB_FUNCTION("JELHf4xPufo", "libSceNpManagerForToolkit", 1, "libSceNpManager",
                 sceNpCheckCallback);
    LIB_FUNCTION("0c7HbXRKUt4", "libSceNpManagerForToolkit", 1, "libSceNpManager",
                 sceNpRegisterStateCallbackForToolkit);
    LIB_FUNCTION("YIvqqvJyjEc", "libSceNpManagerForToolkit", 1, "libSceNpManager",
                 sceNpUnregisterStateCallbackForToolkit);

    LIB_FUNCTION("3jeBu0QFXWU", "libSceNpToolkit", 1, "libSceNpToolkit", GetAvatarUrl);
}

} // namespace Libraries::Gr2Online::NpManager
