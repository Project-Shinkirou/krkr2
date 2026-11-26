# CMake 与构建集成

[← 索引](README.md) · 选型见 [ffi.md](ffi.md)

---

## 1. 入口

```cmake
include(${CMAKE_SOURCE_DIR}/cmake/KrkrRust.cmake)
krkr_rust_init()

krkr_rust_crate(NAME psb CRATE krkr-psb)   # → Krkr::Rust::psb

target_link_libraries(psbfile PRIVATE Krkr::Rust::psb)
target_include_directories(psbfile PRIVATE ${KRKR_BRIDGE_INCLUDE})
```

---

## 2. 输出目录

```text
out/linux/debug/
  rust-target/x86_64-unknown-linux-gnu/debug/libkrkr_psb.a
  bridge/include/krkr/psb.h
```

`CARGO_TARGET_DIR=${CMAKE_BINARY_DIR}/rust-target`（不用仓库根 `target/`）。

---

## 3. KrkrRust.cmake（概念）

```cmake
function(krkr_rust_crate NAME CRATE)
  corrosion_import_crate(MANIFEST_PATH rust/Cargo.toml CRATES ${CRATE})
  corrosion_set_env_vars(${CRATE}
    KRKR_VCPKG_INSTALLED=${KRKR_VCPKG_INSTALLED}
    KRKR_BRIDGE_OUT=${CMAKE_BINARY_DIR}/bridge/include
  )
  add_library(Krkr::Rust::${NAME} ALIAS ${CRATE})
endfunction()
```

```rust
// rust/crates/krkr-psb/build.rs
fn main() {
    krkr_ffi::emit_cbindgen("psb");
    println!("cargo:rerun-if-changed=src/ffi.rs");
}
```

## 4. Android 宿主打包

`shinki/android-host` 提供 `shinki_krkr2_android_host::stage(output)`。Manager 打包工具和原生适配器共用这个入口，生成 Java/AIDL、辅助 JAR、许可证和 JNI 契约，无需构建 Android 原生核心。打包时使用与原生适配器相同的 fork 提交。

打包工具通过 `ACTIVITY_ADAPTER_CLASS` 注册生成目录里的 KrKr2 Activity 生命周期适配器，保持销毁前取消激活、原生线程退出后再释放 Java 资源的顺序。

在仓库根运行以下命令测试独立打包。测试需要访问固定版本的 Cocos 源码归档（已有缓存时无需下载），不需要 Android NDK：

```sh
cargo test --manifest-path shinki/android-host/Cargo.toml --test staging -- --ignored
```
