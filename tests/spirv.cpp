#include "spirv.hpp"
#include <cassert>
#include <cstdio>

int main() {
    constexpr uint32_t header=0x07230203, decorate=0x00040047, stride=6;
    const uint32_t src[] = {
        header,0x00010500,0,50,0,
        0x00020011,1,
        decorate,20,stride,0,
        decorate,21,stride,16,
        decorate,22,33,0,
        decorate,23,stride,0,
        0x0004001c,20,19,14
    };
    const uint32_t wanted[] = {
        header,0x00010500,0,50,0,0x00020011,1,
        decorate,21,stride,16,decorate,22,33,0,0x0004001c,20,19,14
    };
    uint32_t input[sizeof src/4];memcpy(input,src,sizeof src);
    HrShaderCode corrected(input,sizeof input);
    assert(corrected.words && corrected.count==sizeof wanted/4);
    assert(!memcmp(corrected.words,wanted,sizeof wanted));
    assert(!memcmp(input,src,sizeof src));
    assert(!HrShaderCode(corrected.words,corrected.count*4).words);
    assert(!HrShaderCode(nullptr,0).words);
    assert(!HrShaderCode(src,17).words);
    assert(!HrShaderCode(src,sizeof src-4).words);
    assert(!HrShaderCode(src,sizeof src-1).words);
    input[11]=0;
    assert(!HrShaderCode(input,sizeof input).words);
    input[0]=0;
    assert(!HrShaderCode(input,sizeof input).words);
    puts("OK: zero stride, non-zero stride, unrelated decorations, immutable source and bad lengths");
}
