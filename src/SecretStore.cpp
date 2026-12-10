#include "SecretStore.h"

#include <windows.h>
#include <wincrypt.h>

namespace {
    std::string ToBase64(const BYTE* a_data, DWORD a_size) {
        DWORD len = 0;
        if (!CryptBinaryToStringA(a_data, a_size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &len)) return {};
        std::string out(len, '\0');
        if (!CryptBinaryToStringA(a_data, a_size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out.data(), &len)) return {};
        out.resize(len);
        while (!out.empty() && out.back() == '\0') out.pop_back();
        return out;
    }

    std::vector<BYTE> FromBase64(const std::string& a_text) {
        DWORD len = 0;
        if (!CryptStringToBinaryA(a_text.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &len, nullptr, nullptr)) return {};
        std::vector<BYTE> out(len);
        if (!CryptStringToBinaryA(a_text.c_str(), 0, CRYPT_STRING_BASE64, out.data(), &len, nullptr, nullptr)) return {};
        out.resize(len);
        return out;
    }
}

std::string SecretStore::Protect(const std::string& a_plain) {
    if (a_plain.empty()) return {};
    DATA_BLOB in{ static_cast<DWORD>(a_plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(a_plain.data())) };
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Sage API key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        logger::warn("SecretStore: could not encrypt the key (error {})", GetLastError());
        return {};
    }
    std::string text = ToBase64(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return text;
}

std::string SecretStore::Unprotect(const std::string& a_stored) {
    if (a_stored.empty()) return {};
    auto bytes = FromBase64(a_stored);
    if (bytes.empty()) return {};
    DATA_BLOB in{ static_cast<DWORD>(bytes.size()), bytes.data() };
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        logger::warn("SecretStore: could not decrypt the saved key (error {}); set it again in Settings", GetLastError());
        return {};
    }
    std::string plain(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}
