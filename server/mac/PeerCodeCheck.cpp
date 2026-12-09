// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PeerCodeCheck.h"

#include <QFile>

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <bsm/libbsm.h>
#include <sys/socket.h>
#include <sys/un.h>

namespace KRdp::PeerCodeCheck
{
namespace
{
template<typename T>
struct Ref {
    T value = nullptr;
    ~Ref()
    {
        if (value) CFRelease(value);
    }
};

bool fail(QString *error, const QString &what, OSStatus status)
{
    if (error) *error = QStringLiteral("%1 (status %2)").arg(what).arg(int(status));
    return false;
}
}

std::optional<Peer> peerOf(int socket)
{
    audit_token_t token{};
    socklen_t length = sizeof(token);
    if (::getsockopt(socket, SOL_LOCAL, LOCAL_PEERTOKEN, &token, &length) != 0 || length != sizeof(token)) {
        return std::nullopt;
    }
    Peer peer;
    peer.uid = audit_token_to_euid(token);
    peer.pid = audit_token_to_pid(token);
    peer.auditToken = QByteArray(reinterpret_cast<const char *>(&token), sizeof(token));
    return peer;
}

bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error)
{
    const QByteArray path = QFile::encodeName(referencePath);
    Ref<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()), path.size(), false)};
    Ref<SecStaticCodeRef> reference;
    OSStatus status = url.value ? SecStaticCodeCreateWithPath(url.value, kSecCSDefaultFlags, &reference.value) : errSecParam;
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the signature of %1").arg(referencePath), status);
    Ref<SecRequirementRef> requirement;
    status = SecCodeCopyDesignatedRequirement(reference.value, kSecCSDefaultFlags, &requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 is not signed").arg(referencePath), status);

    Ref<CFDataRef> token{CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(peer.auditToken.constData()), peer.auditToken.size())};
    const void *keys[] = {kSecGuestAttributeAudit};
    const void *values[] = {token.value};
    Ref<CFDictionaryRef> attributes{
        CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    Ref<SecCodeRef> code;
    status = SecCodeCopyGuestWithAttributes(nullptr, attributes.value, kSecCSDefaultFlags, &code.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot identify the connecting process"), status);
    status = SecCodeCheckValidity(code.value, kSecCSDefaultFlags, requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("the connecting program is not the paired worker"), status);

    if (requireHardenedRuntime) {
        Ref<CFDictionaryRef> information;
        status = SecCodeCopySigningInformation(reinterpret_cast<SecStaticCodeRef>(code.value), kSecCSDynamicInformation | kSecCSSigningInformation, &information.value);
        if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the connecting program's signing flags"), status);
        const auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(information.value, kSecCodeInfoFlags));
        uint32_t flags = 0;
        if (!number || !CFNumberGetValue(number, kCFNumberSInt32Type, &flags) || !(flags & kSecCodeSignatureRuntime)) {
            return fail(error, QStringLiteral("the connecting program does not use the hardened runtime"), errSecCSReqFailed);
        }
    }
    return true;
}
}
