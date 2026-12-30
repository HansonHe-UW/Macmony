# Sourced by app.sh and session-test.sh. No firmware data in this build.
hr_target=arm64-apple-macos14
hr_spirv=()
cross="${HR_SPIRV_CROSS:-$PWD/build/toolchain/spirv-cross/1.4.363.0}"
if [[ ${HR_DRAW:-1} == 1 && -f "$cross/lib/libspirv-cross-msl.a" ]]; then
    hr_target=arm64-apple-macos27
    clang++ -std=c++17 -O2 -mmacosx-version-min=27.0 -I"$cross/include" \
        -c macos/TranslateStage.cpp -o build/TranslateStage.o
    hr_spirv=(-DHR_DRAW macos/VulkanDraws.swift build/TranslateStage.o \
        -L"$cross/lib" -lspirv-cross-msl -lspirv-cross-glsl -lspirv-cross-core -lc++)
fi
