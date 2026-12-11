#pragma once

// "Copy problem report": everything needed to help a player, in one paste. Settings and
// the end of Sage.log, with API keys and the Windows user name hidden.
namespace Diagnostics {
    std::string BuildReport();
    // Builds the report, copies it to the clipboard and saves it as "problem report.txt" in the Sage folder.
    // Returns a short message for the Settings page.
    std::string CopyReport();
    std::filesystem::path LogFolder();
}
