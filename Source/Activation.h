#pragma once

#include "ActivationPublicKey.h"
#if defined(_WIN32)
#include <Windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#else
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOKitLib.h>
#ifndef kIOPlatformUUIDKey
#define kIOPlatformUUIDKey "IOPlatformUUID"
#endif
#ifndef kIOPlatformSerialNumberKey
#define kIOPlatformSerialNumberKey "IOPlatformSerialNumber"
#endif
#include <Security/Security.h>
#endif
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace activation
{
#if ! defined(_WIN32)
using UCHAR = std::uint8_t;
#endif

inline constexpr char signingContext[] = "HeavenCode|VstActivator|V1|";
inline constexpr char entropyText[] = "HeavenCode/VstActivator/v1";

inline std::string toUpper (std::string value)
{
    std::transform (value.begin(), value.end(), value.begin(),
                    [] (unsigned char c) { return (char) std::toupper (c); });
    return value;
}

inline std::string toLower (std::string value)
{
    std::transform (value.begin(), value.end(), value.begin(),
                    [] (unsigned char c) { return (char) std::tolower (c); });
    return value;
}

inline bool normalizeProductId (const std::string& value, std::string& productId)
{
    productId = toLower (value);
    if (productId.empty() || productId.size() > 96)
        return false;
    for (const unsigned char character : productId)
        if (! std::isalnum (character) && character != '.' && character != '-' && character != '_')
            return false;
    return true;
}

inline bool sha256 (const std::string& value, std::array<UCHAR, 32>& digest)
{
#if defined(_WIN32)
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD objectLength = 0;
    ULONG resultLength = 0;
    std::vector<UCHAR> hashObject;
    bool success = false;

    if (BCryptOpenAlgorithmProvider (&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0
        && BCryptGetProperty (algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR) &objectLength,
                              sizeof (objectLength), &resultLength, 0) >= 0)
    {
        hashObject.resize (objectLength);
        if (BCryptCreateHash (algorithm, &hash, hashObject.data(), objectLength, nullptr, 0, 0) >= 0
            && BCryptHashData (hash, (PUCHAR) value.data(), (ULONG) value.size(), 0) >= 0
            && BCryptFinishHash (hash, digest.data(), (ULONG) digest.size(), 0) >= 0)
            success = true;
    }

    if (hash != nullptr) BCryptDestroyHash (hash);
    if (algorithm != nullptr) BCryptCloseAlgorithmProvider (algorithm, 0);
    return success;
#else
    return value.size() <= (size_t) std::numeric_limits<CC_LONG>::max()
        && CC_SHA256 (value.data(), (CC_LONG) value.size(), digest.data()) != nullptr;
#endif
}

inline bool getMachineCopyId (std::string& copyId, std::string& error)
{
#if defined(_WIN32)
    HKEY key = nullptr;
    if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0,
                       KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
    {
        error = "Could not read the Windows machine ID.";
        return false;
    }

    DWORD type = 0, bytes = 0;
    const auto querySize = RegQueryValueExW (key, L"MachineGuid", nullptr, &type, nullptr, &bytes);
    if (querySize != ERROR_SUCCESS || type != REG_SZ || bytes < sizeof (wchar_t))
    {
        RegCloseKey (key);
        error = "The Windows machine ID is unavailable.";
        return false;
    }

    std::vector<wchar_t> wideValue (bytes / sizeof (wchar_t) + 1, L'\0');
    const auto queryValue = RegQueryValueExW (key, L"MachineGuid", nullptr, &type,
                                               (BYTE*) wideValue.data(), &bytes);
    RegCloseKey (key);
    if (queryValue != ERROR_SUCCESS)
    {
        error = "Could not read the Windows machine ID.";
        return false;
    }

    std::wstring machineGuid (wideValue.data());
    while (! machineGuid.empty() && std::iswspace (machineGuid.back()))
        machineGuid.pop_back();
    for (auto& character : machineGuid)
        character = (wchar_t) std::towupper (character);
    if (machineGuid.empty())
    {
        error = "The Windows machine ID is empty.";
        return false;
    }

    const int utf8Length = WideCharToMultiByte (CP_UTF8, 0, machineGuid.data(),
                                                 (int) machineGuid.size(), nullptr, 0, nullptr, nullptr);
    if (utf8Length <= 0)
    {
        error = "Could not encode the Windows machine ID.";
        return false;
    }

    std::string input ("HCPS96|");
    const auto start = input.size();
    input.resize (start + (size_t) utf8Length);
    if (WideCharToMultiByte (CP_UTF8, 0, machineGuid.data(), (int) machineGuid.size(),
                             input.data() + start, utf8Length, nullptr, nullptr) != utf8Length)
    {
        error = "Could not encode the Windows machine ID.";
        return false;
    }
#else
    const auto service = IOServiceGetMatchingService (kIOMasterPortDefault,
                                                       IOServiceMatching ("IOPlatformExpertDevice"));
    if (service == IO_OBJECT_NULL)
    {
        error = "Could not read the macOS machine ID.";
        return false;
    }

    auto uuidValue = (CFStringRef) IORegistryEntryCreateCFProperty (
        service, CFSTR (kIOPlatformUUIDKey), kCFAllocatorDefault, 0);
    IOObjectRelease (service);
    if (uuidValue == nullptr || CFGetTypeID (uuidValue) != CFStringGetTypeID())
    {
        if (uuidValue != nullptr) CFRelease (uuidValue);
        error = "The macOS machine ID is unavailable.";
        return false;
    }

    std::array<char, 128> machineUuid {};
    const auto encoded = CFStringGetCString (uuidValue, machineUuid.data(),
                                              (CFIndex) machineUuid.size(), kCFStringEncodingUTF8);
    CFRelease (uuidValue);
    if (! encoded)
    {
        error = "Could not encode the macOS machine ID.";
        return false;
    }

    std::string input ("HCPS96|");
    input += toUpper (machineUuid.data());
#endif

    std::array<UCHAR, 32> digest {};
    if (! sha256 (input, digest))
    {
        error = "Could not create the machine activation ID.";
        return false;
    }

    static constexpr char hex[] = "0123456789ABCDEF";
    copyId.clear();
    copyId.reserve (digest.size() * 2);
    for (const auto byte : digest)
    {
        copyId.push_back (hex[byte >> 4]);
        copyId.push_back (hex[byte & 0x0f]);
    }
    return true;
}

inline bool decodeHex (const std::string& value, std::vector<UCHAR>& bytes)
{
    if (value.empty() || value.size() % 2 != 0)
        return false;

    auto nibble = [] (unsigned char c) -> int
    {
        if (c >= '0' && c <= '9') return c - '0';
        c = (unsigned char) std::toupper (c);
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    bytes.clear();
    bytes.reserve (value.size() / 2);
    for (size_t i = 0; i < value.size(); i += 2)
    {
        const int high = nibble ((unsigned char) value[i]);
        const int low = nibble ((unsigned char) value[i + 1]);
        if (high < 0 || low < 0)
            return false;
        bytes.push_back ((UCHAR) ((high << 4) | low));
    }
    return true;
}

inline std::string encodeHex (const UCHAR* bytes, size_t count)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve (count * 2);
    for (size_t i = 0; i < count; ++i)
    {
        result.push_back (hex[bytes[i] >> 4]);
        result.push_back (hex[bytes[i] & 0x0f]);
    }
    return result;
}

inline bool verifyCode (const std::string& product, const std::string& copyId,
                        const std::string& code, std::string& error)
{
    std::string productId;
    std::vector<UCHAR> copyIdBytes;
    const auto normalizedId = toUpper (copyId);
    if (! normalizeProductId (product, productId)
        || normalizedId.size() != 64 || ! decodeHex (normalizedId, copyIdBytes)
        || copyIdBytes.size() != 32)
    {
        error = "Plugin ID or Copy ID is invalid.";
        return false;
    }

    std::vector<UCHAR> signature;
    if (! decodeHex (code, signature) || signature.size() != 64)
    {
        error = "Invalid activation code.";
        return false;
    }

    std::array<UCHAR, 32> digest {};
    if (! sha256 (std::string (signingContext) + productId + "|" + normalizedId, digest))
    {
        error = "Could not verify the activation code.";
        return false;
    }

#if defined(_WIN32)
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE publicKey = nullptr;
    const auto openStatus = BCryptOpenAlgorithmProvider (&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0);
    if (openStatus < 0
        || BCryptImportKeyPair (algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &publicKey,
                                (PUCHAR) publicKeyBlob, (ULONG) publicKeyBlobSize, 0) < 0)
    {
        if (publicKey != nullptr) BCryptDestroyKey (publicKey);
        if (algorithm != nullptr) BCryptCloseAlgorithmProvider (algorithm, 0);
        error = "Could not load the activation verification key.";
        return false;
    }

    const auto status = BCryptVerifySignature (publicKey, nullptr, digest.data(), (ULONG) digest.size(),
                                                signature.data(), (ULONG) signature.size(), 0);
    BCryptDestroyKey (publicKey);
    BCryptCloseAlgorithmProvider (algorithm, 0);
    if (status < 0)
    {
        error = "Invalid activation code.";
        return false;
    }
#else
    std::array<UCHAR, 65> uncompressedPublicKey {};
    uncompressedPublicKey[0] = 0x04;
    std::copy (publicKeyBlob + 8, publicKeyBlob + publicKeyBlobSize,
               uncompressedPublicKey.begin() + 1);
    const auto keyData = CFDataCreate (kCFAllocatorDefault, uncompressedPublicKey.data(),
                                       (CFIndex) uncompressedPublicKey.size());
    const int keySizeInBits = 256;
    const auto keySize = CFNumberCreate (kCFAllocatorDefault, kCFNumberIntType, &keySizeInBits);
    if (keyData == nullptr || keySize == nullptr)
    {
        if (keySize != nullptr) CFRelease (keySize);
        if (keyData != nullptr) CFRelease (keyData);
        error = "Could not load the activation verification key.";
        return false;
    }

    const void* keyNames[] = { kSecAttrKeyType, kSecAttrKeyClass, kSecAttrKeySizeInBits };
    const void* keyValues[] = { kSecAttrKeyTypeECSECPrimeRandom, kSecAttrKeyClassPublic, keySize };
    const auto keyAttributes = CFDictionaryCreate (kCFAllocatorDefault, keyNames, keyValues, 3,
                                                    &kCFTypeDictionaryKeyCallBacks,
                                                    &kCFTypeDictionaryValueCallBacks);
    if (keyAttributes == nullptr)
    {
        CFRelease (keySize);
        CFRelease (keyData);
        error = "Could not load the activation verification key.";
        return false;
    }

    CFErrorRef keyError = nullptr;
    const auto publicKey = SecKeyCreateWithData (keyData, keyAttributes, &keyError);
    CFRelease (keyAttributes);
    CFRelease (keySize);
    CFRelease (keyData);
    if (keyError != nullptr) CFRelease (keyError);
    if (publicKey == nullptr)
    {
        error = "Could not load the activation verification key.";
        return false;
    }

    std::vector<UCHAR> derSignature { 0x30, 0 };
    auto appendInteger = [&derSignature] (const UCHAR* integer)
    {
        size_t firstByte = 0;
        while (firstByte < 31 && integer[firstByte] == 0)
            ++firstByte;
        const auto needsPadding = (integer[firstByte] & 0x80) != 0;
        derSignature.push_back (0x02);
        derSignature.push_back ((UCHAR) (32 - firstByte + (needsPadding ? 1 : 0)));
        if (needsPadding)
            derSignature.push_back (0);
        derSignature.insert (derSignature.end(), integer + firstByte, integer + 32);
    };
    appendInteger (signature.data());
    appendInteger (signature.data() + 32);
    derSignature[1] = (UCHAR) (derSignature.size() - 2);

    const auto digestData = CFDataCreate (kCFAllocatorDefault, digest.data(), (CFIndex) digest.size());
    const auto signatureData = CFDataCreate (kCFAllocatorDefault, derSignature.data(),
                                             (CFIndex) derSignature.size());
    if (digestData == nullptr || signatureData == nullptr)
    {
        if (signatureData != nullptr) CFRelease (signatureData);
        if (digestData != nullptr) CFRelease (digestData);
        CFRelease (publicKey);
        error = "Could not verify the activation code.";
        return false;
    }

    CFErrorRef verifyError = nullptr;
    const auto verified = SecKeyVerifySignature (publicKey,
        kSecKeyAlgorithmECDSASignatureDigestX962SHA256, digestData, signatureData, &verifyError);
    if (verifyError != nullptr) CFRelease (verifyError);
    CFRelease (signatureData);
    CFRelease (digestData);
    CFRelease (publicKey);
    if (! verified)
    {
        error = "Invalid activation code.";
        return false;
    }
#endif
    return true;
}

#if defined(_WIN32)
inline std::wstring privateKeyPath()
{
    wchar_t localAppData[32768] {};
    const DWORD length = GetEnvironmentVariableW (L"LOCALAPPDATA", localAppData, (DWORD) std::size (localAppData));
    if (length == 0 || length >= std::size (localAppData))
        return {};
    return std::wstring (localAppData, length) + L"\\HeavenCode\\VstActivator\\activation-private.dpapi";
}

inline bool loadPrivateKey (std::vector<UCHAR>& privateKey, std::string& error)
{
    const auto path = privateKeyPath();
    if (path.empty())
    {
        error = "LOCALAPPDATA is unavailable.";
        return false;
    }

    std::ifstream file (std::filesystem::path (path), std::ios::binary);
    if (! file)
    {
        error = "Developer signing key was not found for this Windows account.";
        return false;
    }
    std::vector<UCHAR> protectedData ((std::istreambuf_iterator<char> (file)),
                                      std::istreambuf_iterator<char>());
    if (protectedData.empty() || protectedData.size() > 4096)
    {
        error = "Developer signing key file is invalid.";
        return false;
    }

    DATA_BLOB input { (DWORD) protectedData.size(), protectedData.data() };
    DATA_BLOB entropy { (DWORD) (sizeof (entropyText) - 1), (BYTE*) entropyText };
    DATA_BLOB output {};
    if (! CryptUnprotectData (&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
    {
        error = "Could not decrypt the developer signing key for this Windows account.";
        return false;
    }

    privateKey.assign (output.pbData, output.pbData + output.cbData);
    SecureZeroMemory (output.pbData, output.cbData);
    LocalFree (output.pbData);
    if (privateKey.size() != 104)
    {
        SecureZeroMemory (privateKey.data(), privateKey.size());
        privateKey.clear();
        error = "Developer signing key has an invalid format.";
        return false;
    }
    return true;
}

inline bool createCode (const std::string& product, const std::string& copyId,
                        std::string& code, std::string& error)
{
    std::string productId;
    const auto normalizedId = toUpper (copyId);
    std::vector<UCHAR> copyIdBytes;
    if (! normalizeProductId (product, productId)
        || normalizedId.size() != 64 || ! decodeHex (normalizedId, copyIdBytes) || copyIdBytes.size() != 32)
    {
        error = "Enter a valid Plugin ID and 64-character Copy ID.";
        return false;
    }

    std::vector<UCHAR> privateKeyBlob;
    if (! loadPrivateKey (privateKeyBlob, error))
        return false;

    std::array<UCHAR, 32> digest {};
    if (! sha256 (std::string (signingContext) + productId + "|" + normalizedId, digest))
    {
        SecureZeroMemory (privateKeyBlob.data(), privateKeyBlob.size());
        error = "Could not prepare the activation code.";
        return false;
    }

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE signingKey = nullptr;
    NTSTATUS status = BCryptOpenAlgorithmProvider (&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0);
    if (status >= 0)
        status = BCryptImportKeyPair (algorithm, nullptr, BCRYPT_ECCPRIVATE_BLOB, &signingKey,
                                      privateKeyBlob.data(), (ULONG) privateKeyBlob.size(), 0);

    SecureZeroMemory (privateKeyBlob.data(), privateKeyBlob.size());
    if (status < 0)
    {
        if (signingKey != nullptr) BCryptDestroyKey (signingKey);
        if (algorithm != nullptr) BCryptCloseAlgorithmProvider (algorithm, 0);
        error = "Could not load the developer signing key.";
        return false;
    }

    std::array<UCHAR, 64> signature {};
    ULONG signatureLength = 0;
    status = BCryptSignHash (signingKey, nullptr, digest.data(), (ULONG) digest.size(),
                             signature.data(), (ULONG) signature.size(), &signatureLength, 0);
    BCryptDestroyKey (signingKey);
    BCryptCloseAlgorithmProvider (algorithm, 0);
    if (status < 0 || signatureLength != signature.size())
    {
        error = "Could not generate the activation code.";
        return false;
    }

    code = encodeHex (signature.data(), signature.size());
    return true;
}
#endif
}
