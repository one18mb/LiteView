// 构建期工具：把 src/shaders.hlsl 编译成 C++ 字节数组头。
// 构建：x86_64-w64-mingw32-g++ -std=c++17 -O2 tools/gen_shaders.cpp \
//           -o gen_shaders.exe -ld3dcompiler
// 运行（Windows 侧，WSL interop 也可）：
//   gen_shaders.exe shaders.hlsl shaders_generated.h
#include <windows.h>
#include <d3dcompiler.h>

#include <cstdio>
#include <string>
#include <vector>

static bool ReadAll(const char* path, std::string* out)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char buf[4096];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

static bool Compile(const std::string& src, const char* entry, const char* target,
                    ID3DBlob** blob)
{
    ID3DBlob* errors = nullptr;
    HRESULT hr = D3DCompile(src.data(), src.size(), "shaders.hlsl", nullptr, nullptr,
                            entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &errors);
    if (errors) {
        fprintf(stderr, "%s\n", static_cast<const char*>(errors->GetBufferPointer()));
        errors->Release();
    }
    return SUCCEEDED(hr) && *blob;
}

static void WriteArray(FILE* f, const char* name, ID3DBlob* blob)
{
    const unsigned char* p = static_cast<const unsigned char*>(blob->GetBufferPointer());
    const size_t n = blob->GetBufferSize();
    fprintf(f, "static const unsigned char %s[] = {\n", name);
    for (size_t i = 0; i < n; ++i) {
        fprintf(f, "0x%02x,", p[i]);
        if (i % 16 == 15) fputc('\n', f);
    }
    fprintf(f, "\n};\nstatic const unsigned int %sSize = %u;\n\n", name,
            static_cast<unsigned>(n));
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: gen_shaders <shaders.hlsl> <out.h>\n");
        return 2;
    }

    std::string src;
    if (!ReadAll(argv[1], &src)) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 1;
    }

    ID3DBlob* vs = nullptr;
    ID3DBlob* smooth = nullptr;
    ID3DBlob* exact = nullptr;
    ID3DBlob* sharp = nullptr;
    if (!Compile(src, "VSMain", "vs_4_0", &vs) ||
        !Compile(src, "PSSmooth", "ps_4_0", &smooth) ||
        !Compile(src, "PSExact", "ps_4_0", &exact) ||
        !Compile(src, "PSSharp", "ps_4_0", &sharp)) {
        return 1;
    }

    FILE* f = fopen(argv[2], "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", argv[2]);
        return 1;
    }
    fprintf(f, "#pragma once\n\n// 由 tools/gen_shaders.cpp 从 src/shaders.hlsl 生成，勿手改。\n\n");
    WriteArray(f, "kShaderVS", vs);
    WriteArray(f, "kShaderSmooth", smooth);
    WriteArray(f, "kShaderExact", exact);
    WriteArray(f, "kShaderSharp", sharp);
    fclose(f);

    vs->Release();
    smooth->Release();
    exact->Release();
    sharp->Release();
    return 0;
}
