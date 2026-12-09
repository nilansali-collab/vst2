#include "../Source/Activation.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

static void require (bool condition, const char* message)
{
    if (! condition)
    {
        std::fprintf (stderr, "%s\n", message);
        std::exit (1);
    }
}

int main()
{
    const std::string productId =
        std::string ("com.heavencode.risync.v") + AETHERIS_ACTIVATION_VERSION;
    std::string copyId, error;
    require (activation::getMachineCopyId (copyId, error), "Could not read the machine ID.");
    require (copyId.size() == 64, "Plugin Copy ID must have 64 characters.");
    for (const unsigned char character : copyId)
        require (std::isxdigit (character) && ! std::islower (character),
                 "Plugin Copy ID must be uppercase hexadecimal.");

    require (! activation::verifyCode (productId, copyId, "not-a-code", error),
             "Malformed activation code was accepted.");
    require (error == "Invalid activation code.", "Malformed activation error message changed.");

#if defined(_WIN32)
    std::error_code fileError;
    if (std::filesystem::exists (activation::privateKeyPath(), fileError) && ! fileError)
    {
        std::string code;
        require (activation::createCode (productId, copyId, code, error),
                 "Existing VST Activator signing key could not generate a RI-SYNC code.");
        require (activation::verifyCode (productId, copyId, code, error),
                 "A generated RI-SYNC activation code did not verify.");

        auto otherCopyId = copyId;
        otherCopyId[0] = otherCopyId[0] == '0' ? '1' : '0';
        require (! activation::verifyCode (productId, otherCopyId, code, error),
                 "RI-SYNC activation worked for a different Plugin Copy ID.");
        require (error == "Invalid activation code.",
                 "A mismatched RI-SYNC activation code must use the generic error message.");
        require (! activation::verifyCode ("com.heavencode.anotherplugin", copyId, code, error),
                 "RI-SYNC activation worked for a different Plugin Product ID.");
        require (! activation::verifyCode ("com.heavencode.risync.v1.1.0", copyId, code, error),
                 "RI-SYNC activation worked for a different release version.");
        require (! activation::verifyCode ("com.heavencode.risync", copyId, code, error),
                 "A version-specific code also worked with the legacy unversioned Product ID.");
    }
#endif
}
