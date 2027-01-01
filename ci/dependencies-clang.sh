# The llvm-mingw build for the host (Linux) architecture.
# Updated by Renovate, whose renovate.json matches the format of these lines.
case $(uname -m) in
aarch64|arm64)
    llvm_release=20261215 llvm_host=aarch64
    llvm_sum=8285046ceb5fb848bcdb8db2bdaef075725453b128ab339f8d4498140dd62eb5
    ;;
*)
    llvm_release=20261215 llvm_host=x86_64
    llvm_sum=7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be
    ;;
esac
llvm_basename=llvm-mingw-$llvm_release-ucrt-ubuntu-22.04-$llvm_host
llvm_archive=$llvm_basename.tar.xz
