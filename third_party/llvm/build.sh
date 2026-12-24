#!/bin/bash
# Compile the parts of LLVM that the shader compiler needs for Intel apps. Homebrew has them for Apple silicon only.
set -euo pipefail
PROJECT="$(cd "$(dirname "$0")/../.." && pwd)"
ROOT="$PROJECT/build/llvm"
ARCHIVE="${PECTIN_INPUTS:-$PROJECT/inputs}/llvm-project-23.1.7.src.tar.xz"
TOOLS=/opt/homebrew/opt/llvm/bin
SOURCE="$ROOT/source"
BUILD="$ROOT/x86_64"
revision=$(shasum -a 256 "$0" | cut -d' ' -f1)
if [[ -f "$ROOT/lib/libllvm.a" && "$(cat "$ROOT/.revision" 2>/dev/null)" == "$revision" ]]; then exit 0; fi

hash=$(shasum -a 256 "$ARCHIVE" | cut -d' ' -f1)
test "$hash" = dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c || { echo "Unexpected LLVM 23.1.7 archive" >&2; exit 1; }
rm -rf "$ROOT"
mkdir -p "$SOURCE" "$ROOT/lib"
tar -xf "$ARCHIVE" -C "$SOURCE" --strip-components 1 --exclude '*/test/*' --exclude '*/unittests/*' --exclude '*/docs/*' \
    'llvm-project-*/llvm' 'llvm-project-*/cmake' 'llvm-project-*/third-party' 'llvm-project-*/libc'

cmake -G Ninja -S "$SOURCE/llvm" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Darwin \
    -DCMAKE_C_COMPILER="$(xcrun -f clang)" -DCMAKE_CXX_COMPILER="$(xcrun -f clang++)" \
    -DCMAKE_OSX_SYSROOT="$(xcrun --sdk macosx --show-sdk-path)" \
    -DCMAKE_OSX_ARCHITECTURES=x86_64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DLLVM_HOST_TRIPLE=x86_64-apple-darwin \
    -DLLVM_NATIVE_TOOL_DIR="$TOOLS" -DLLVM_TABLEGEN="$TOOLS/llvm-tblgen" -DLLVM_TARGETS_TO_BUILD= \
    -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_BINDINGS=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_BUILD_UTILS=OFF \
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF \
    > "$ROOT/configure.log" || { tail -20 "$ROOT/configure.log" >&2; exit 1; }

# Whole libraries that end up in the driver, and single files of the large pass libraries.
libraries='Analysis|AsmParser|BinaryFormat|BitReader|BitstreamReader|Core|DebugInfoDWARF|DebugInfoDWARFLowLevel|Demangle'
libraries+='|InstCombine|MC|MCParser|Object|ProfileData|Remarks|Support|Target|TargetParser|TextAPI|TransformUtils'
files='IRReader/IRReader|Linker/(IRMover|LinkModules)|Transforms/IPO/(AlwaysInliner|GlobalOpt|Inliner)'
files+='|Transforms/Scalar/(DeadStoreElimination|EarlyCSE|SROA|SimplifyCFGPass)'
cd "$BUILD"
ninja -t targets all | sed -n 's/^\(lib\/.*\.o\): .*/\1/p' | grep -E \
    "/LLVM($libraries)\.dir/|^lib/($(sed -E 's#(IRReader|Linker|IPO|Scalar)/#\1/CMakeFiles/[A-Za-z]*.dir/#g' <<< "$files"))\.cpp\.o$" > objects
xargs ninja < objects
xargs "$TOOLS/llvm-ar" rcs "$ROOT/lib/libllvm.a" < objects
echo "$revision" > "$ROOT/.revision"
