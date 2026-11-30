#include "../src/plugin/ApoBridge.h"
#include "../src/plugin/ApoConfig.h"

#include <cstdio>
#include <cstdlib>

#if JUCE_WINDOWS
#include <windows.h>
#endif

static void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

int main() {
    const juce::TemporaryFile temp(juce::String(".apo"));
    const auto folder = temp.getFile();
    check(folder.createDirectory().wasOk(), "make temporary APO config folder");
    struct Cleanup {
        juce::File folder;
        ~Cleanup() { folder.deleteRecursively(); }
    } cleanup { folder };

    const auto path = folder.getFullPathName();
#if JUCE_WINDOWS
    check(SetEnvironmentVariableW(L"BTEQ_APO_CONFIG_DIR", path.toWideCharPointer()) != 0, "set config override");
#else
    check(setenv("BTEQ_APO_CONFIG_DIR", path.toRawUTF8(), 1) == 0, "set config override");
#endif

    const juce::String original = "Preamp: -3 dB\r\n";
    const auto config = folder.getChildFile("config.txt");
    const auto output = folder.getChildFile(bteq::apo::kFileName);
    check(config.replaceWithText(original), "create main APO config");

    ApoBridge bridge;
    juce::String error;
    check(bridge.start(error), "start APO bridge");
    const auto takenOver = config.loadFileAsString();
    const juce::String eq = "Preamp: -6 dB\r\n";
    bridge.update(eq, 0);
    check(output.loadFileAsString() == eq, "write the initial EQ");

    const juce::Time oldModificationTime(2020, 0, 1, 0, 0);
    check(output.setLastModificationTime(oldModificationTime), "set an identifiable file time");
    const auto savedModificationTime = output.getLastModificationTime();
    bridge.update(eq, 200);
    check(output.getLastModificationTime() == savedModificationTime, "skip an unchanged file");

    check(output.deleteFile(), "remove the generated APO file while the bridge is running");
    bridge.update(eq, 201);
    check(output.loadFileAsString() == eq, "recreate the missing file with the current EQ");
    check(config.loadFileAsString() == takenOver, "recovery preserves the main APO config");

    check(output.deleteFile(), "remove the output again");
    check(output.createDirectory().wasOk(), "block writes with a directory at the output path");
    check(output.getChildFile("keep.txt").replaceWithText("keep"), "make the blocking directory nonempty");
    bridge.update(eq, 401);
    check(bridge.writeError().isNotEmpty(), "report a failed write");
    check(output.deleteRecursively(), "remove the blocking directory");

    bridge.update(eq, 402);
    check(!output.exists(), "throttle retries after a failure");
    bridge.update(eq, 601);
    check(output.loadFileAsString() == eq, "retry successfully without an EQ change");
    check(bridge.writeError().isEmpty(), "clear the error after recovery");

    bridge.stop();
    check(config.loadFileAsString() == original, "restore the original APO config");
    check(output.deleteFile(), "remove the inactive include");
    bridge.update(eq, 1000);
    check(!output.exists(), "leave the file absent when Equalizer APO output is off");
    return 0;
}
