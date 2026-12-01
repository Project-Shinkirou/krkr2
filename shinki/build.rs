use shinki_emu_build::{android_ndk, configure_cmake, inputs, vcpkg, write_core_build_manifest, BuildAsset, CoreBuildManifest};
use std::{env, fs, path::{Path, PathBuf}, process::Command};
mod static_link;
mod command;

const ANDROID_API: u32 = 28;

fn verify_bison(path: &Path) -> Result<(), String> {
    let output = Command::new(path).arg("--version").output()
        .map_err(|error| format!("{}: {error}", path.display()))?;
    if !output.status.success() {
        return Err(format!("{} --version exited {}", path.display(), output.status));
    }
    let text = String::from_utf8(output.stdout)
        .map_err(|error| format!("{} --version: {error}", path.display()))?;
    let first = text.lines().next().unwrap_or("");
    let version = first.split_ascii_whitespace().find_map(|token| {
        let mut parts = token.split('.');
        let major = parts.next()?.parse::<u32>().ok()?;
        let minor = parts.next()?.parse::<u32>().ok()?;
        let patch = parts.next().unwrap_or("0").parse::<u32>().ok()?;
        Some((major, minor, patch))
    }).ok_or_else(|| format!("{}: cannot parse Bison version from {first:?}", path.display()))?;
    if version < (3, 8, 2) {
        return Err(format!("{} reports {first:?}; the grammar requires Bison >= 3.8.2", path.display()));
    }
    Ok(())
}


fn build() -> Result<(), Box<dyn std::error::Error>> {
    let target = env::var("TARGET")?;
    let android = target.ends_with("-linux-android");
    let ios = target.contains("apple-ios");
    if !android && !ios {
        return Err(format!("KrKr2 requires Android or iOS, got {target}").into());
    }
    let adapter = PathBuf::from(env::var_os("CARGO_MANIFEST_DIR").ok_or("missing manifest directory")?);
    let root = adapter.parent().ok_or("missing upstream source directory")?;
    let installation = vcpkg::install_core(root, "krkr2")?;
    let installed = installation.install_root.join("installed");
    let toolchain = installation.root.join("scripts/buildsystems/vcpkg.cmake");
    let bison = inputs::bison()?;
    verify_bison(&bison)?;
    let static_build = ios || cfg!(feature = "static");
    let native_tools = static_link::prepare_tools(&target)?;
    println!("cargo:rerun-if-changed={}", root.join("cpp").display());
    println!("cargo:rerun-if-changed={}", root.join("CMakeLists.txt").display());
    println!("cargo:rerun-if-changed=native");
    let mut definitions = vec![
        ("KRKR2_SHINKI_EMU".into(), "ON".into()),
        ("KRKR2_SHINKI_EMU_STATIC".into(), if static_build { "ON" } else { "OFF" }.into()),
        ("ENABLE_TESTS".into(), "OFF".into()),
        ("BUILD_TOOLS".into(), "OFF".into()),
        ("CMAKE_TOOLCHAIN_FILE".into(), toolchain.to_string_lossy().replace('\\', "/")),
        ("VCPKG_INSTALLED_DIR".into(), installed.to_string_lossy().replace('\\', "/")),
        ("BISON_EXECUTABLE".into(), bison.to_string_lossy().replace('\\', "/")),
        ("VCPKG_TARGET_TRIPLET".into(), installation.triplet),
    ];
    if android {
        println!("cargo:rerun-if-changed=android");
        let abi = match env::var("CARGO_CFG_TARGET_ARCH")?.as_str() {
            "aarch64" => "arm64-v8a", "x86_64" => "x86_64",
            other => return Err(format!("unsupported Android architecture {other}").into()),
        };
        definitions.extend([("ANDROID".into(), "ON".into()), ("ANDROID_ABI".into(), abi.into()), ("ANDROID_PLATFORM".into(), format!("android-{ANDROID_API}"))]);
        let ndk = android_ndk()?;
        definitions.push(("VCPKG_CHAINLOAD_TOOLCHAIN_FILE".into(), ndk.join("build/cmake/android.toolchain.cmake").to_string_lossy().replace('\\', "/")));
    } else {
        definitions.extend([("APPLE".into(), "ON".into()), ("IOS".into(), "ON".into())]);
        let arch = if target.starts_with("aarch64-") { "arm64" } else { "x86_64" };
        let sdk = if target.ends_with("ios-sim") || target.starts_with("x86_64-") {
            "iphonesimulator"
        } else {
            "iphoneos"
        };
        definitions.extend([
            ("CMAKE_SYSTEM_NAME".into(), "iOS".into()),
            ("CMAKE_OSX_ARCHITECTURES".into(), arch.into()),
            ("CMAKE_OSX_SYSROOT".into(), sdk.into()),
            ("CMAKE_OSX_DEPLOYMENT_TARGET".into(), "16.0".into()),
        ]);
    }
    let query = PathBuf::from(env::var_os("OUT_DIR").ok_or("missing OUT_DIR")?).join("native/.cmake/api/v1/query");
    fs::create_dir_all(&query)?;
    fs::write(query.join("codemodel-v2"), "")?;
    let native = configure_cmake(root, &definitions, &["shinki_emu_krkr2"])?;
    let directory = native.join("shinki");
    let library = static_link::link(&native, &directory.join("libshinki_emu_krkr2.a"), &native_tools, static_build)?;
    let mut manifest = CoreBuildManifest::new("krkr2", if static_build { "native-static" } else { "native-shared" })?;
    manifest.native_library = Some(library);
    manifest.resources.push(BuildAsset { source: directory.join("Resources"), dest: "Resources".into() });
    for name in ["LICENSE", "MODIFICATIONS.md"] {
        manifest.licenses.push(BuildAsset { source: root.join(name), dest: format!("licenses/krkr2/{name}") });
    }
    manifest.licenses.push(BuildAsset {
        source: root.join(".shinki/NotoSansCJK-OFL-1.1.txt"),
        dest: "licenses/krkr2/fonts/NotoSansCJK-OFL-1.1.txt".into(),
    });
    let share = installation.prefix.join("share");
    for entry in fs::read_dir(share)? {
        let entry = entry?;
        let notice = entry.path().join("copyright");
        if notice.is_file() {
            manifest.licenses.push(BuildAsset { source: notice, dest: format!("licenses/krkr2/vcpkg/{}/copyright", entry.file_name().to_string_lossy()) });
        }
    }
    // The standalone Android host has its own packaging job and receipt.
    if android && static_build {
        let java = directory.join("Resources/android-host");
        shinki_krkr2_android_host::stage(&java)?;
        manifest.licenses.push(BuildAsset { source: java.join("licenses"), dest: "licenses/krkr2/android-java".into() });
    }
    write_core_build_manifest(&manifest)?;
    Ok(())
}

fn main() {
    if let Err(error) = build() { panic!("KrKr2 native core build failed: {error}"); }
}
