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

/** The static code at \a path (released by its Ref). */
bool staticCodeAt(const QString &path, Ref<SecStaticCodeRef> &code, QString *error)
{
    const QByteArray encoded = QFile::encodeName(path);
    Ref<CFURLRef> url{CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(encoded.constData()), encoded.size(), false)};
    const OSStatus status = url.value ? SecStaticCodeCreateWithPath(url.value, kSecCSDefaultFlags, &code.value) : errSecParam;
    if (status != errSecSuccess) return fail(error, QStringLiteral("cannot read the signature of %1").arg(path), status);
    return true;
}

/** The static code at \a path and its designated requirement. */
bool requirementOf(const QString &path, Ref<SecStaticCodeRef> &code, Ref<SecRequirementRef> &requirement, QString *error)
{
    if (!staticCodeAt(path, code, error)) return false;
    const OSStatus status = SecCodeCopyDesignatedRequirement(code.value, kSecCSDefaultFlags, &requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 is not signed").arg(path), status);
    return true;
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
    Ref<SecStaticCodeRef> reference;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(referencePath, reference, requirement, error)) return false;

    Ref<CFDataRef> token{CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(peer.auditToken.constData()), peer.auditToken.size())};
    const void *keys[] = {kSecGuestAttributeAudit};
    const void *values[] = {token.value};
    Ref<CFDictionaryRef> attributes{
        CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)};
    Ref<SecCodeRef> code;
    OSStatus status = SecCodeCopyGuestWithAttributes(nullptr, attributes.value, kSecCSDefaultFlags, &code.value);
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

QString designatedRequirement(const QString &path, QString *error)
{
    Ref<SecStaticCodeRef> code;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(path, code, requirement, error)) return {};
    Ref<CFStringRef> text;
    const OSStatus status = SecRequirementCopyString(requirement.value, kSecCSDefaultFlags, &text.value);
    if (status != errSecSuccess || !text.value) {
        fail(error, QStringLiteral("cannot print the requirement of %1").arg(path), status != errSecSuccess ? status : errSecCSReqFailed);
        return {};
    }
    return QString::fromCFString(text.value);
}

bool staticMatches(const QString &candidatePath, const QString &referencePath, QString *error)
{
    Ref<SecStaticCodeRef> reference;
    Ref<SecRequirementRef> requirement;
    if (!requirementOf(referencePath, reference, requirement, error)) return false;
    Ref<SecStaticCodeRef> candidate;
    if (!staticCodeAt(candidatePath, candidate, error)) return false;
    const OSStatus status = SecStaticCodeCheckValidity(candidate.value, kSecCSDefaultFlags, requirement.value);
    if (status != errSecSuccess) return fail(error, QStringLiteral("%1 does not satisfy the requirement of %2").arg(candidatePath, referencePath), status);
    return true;
}
}
