#pragma once

// Encrypts secrets (API keys) with the current Windows user's account (DPAPI), so Sage.ini never holds
// them as plain text. Only the same Windows user on the same PC can decrypt them.
namespace SecretStore {
    std::string Protect(const std::string& a_plain);      // base64 text, "" on failure or empty input
    std::string Unprotect(const std::string& a_stored);   // "" on failure or empty input
}
