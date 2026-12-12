llvm_release=20261202
# The llvm-mingw build for the host (Linux) architecture
case $(uname -m) in
aarch64|arm64)
    llvm_host=aarch64
    llvm_sum=b2cf20bc5e8ca2a1c9a15b4d060ab8de51cde47df4c98dd3eb4e7fab755bf4b7
    ;;
*)
    llvm_host=x86_64
    llvm_sum=a6e2251b0e80035795726afe6b8f5be7c095826ff28434188ce18c4b82f0802b
    ;;
esac
llvm_basename=llvm-mingw-$llvm_release-ucrt-ubuntu-22.04-$llvm_host
llvm_archive=$llvm_basename.tar.xz
