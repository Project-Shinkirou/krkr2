//! Stage the Java consumers of the pinned SDL3 library.
use flate2::read::GzDecoder;
use shinki_emu_build::inputs::download_sha512;
use std::{error::Error, fs, io::{BufReader, Read}, path::Path};
type Result<T, E = Box<dyn Error>> = std::result::Result<T, E>;

pub fn stage(output: &Path) -> Result<()> {
    let adapter = Path::new(concat!(env!("CARGO_MANIFEST_DIR"), "/.."));
    let java = output.join("java");
    let sources = java.join("org/krkrsd/app");
    let bridge = java.join("org/shinkirou/krk2");
    let licenses = output.join("licenses");
    for path in [&sources, &bridge, &licenses, &output.join("libs")] {
        fs::create_dir_all(path)?;
    }
    let archive = download_sha512(
        "https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.8.tar.gz",
        "df5a323af7ac366661a3c0e887969c72584d232f3cc211419d59b0487b620b6b2859d4549c9e8df002ee489290062e466fcfddf7edc0872a37b1f2845e81c0f3",
        "libsdl-org-SDL-release-3.4.8.tar.gz",
    )?;
    let mut archive = tar::Archive::new(GzDecoder::new(BufReader::new(fs::File::open(archive)?)));
    for entry in archive.entries()? {
        let mut entry = entry?;
        if !entry.header().entry_type().is_file() { continue; }
        let name = entry.path()?.into_owned();
        let relative = name.strip_prefix("SDL-release-3.4.8")?;
        if relative == Path::new("LICENSE.txt") {
            entry.unpack(licenses.join("SDL-LICENSE.txt"))?;
        } else if relative.parent() == Some(Path::new("android-project/app/src/main/java/org/libsdl/app"))
            && relative.extension().and_then(|s| s.to_str()) == Some("java") {
            let mut text = String::new();
            entry.read_to_string(&mut text)?;
            fs::write(sources.join(relative.file_name().unwrap()),
                      text.replace("org.libsdl.app", "org.krkrsd.app").replace("org/libsdl/app", "org/krkrsd/app"))?;
        }
    }
    for file in [sources.join("SDLActivity.java"), sources.join("SDL.java"), licenses.join("SDL-LICENSE.txt")] {
        if !file.is_file() { return Err(format!("missing pinned input: {}", file.display()).into()); }
    }
    fs::copy(adapter.join("android/KrkrHost.java"), bridge.join("KrkrHost.java"))?;
    fs::copy(adapter.join("android/AndroidActivityAdapter.java"),
             bridge.join("AndroidActivityAdapter.java"))?;
    let mut contracts = Vec::new();
    for (name, signature, native) in [
        ("bindSDL", "()V", true),
        ("initialize", "(Landroid/app/Activity;)V", false),
        ("prepareActivity", "(Landroid/app/Activity;)V", false),
        ("cancelActivation", "(Landroid/app/Activity;)V", false),
        ("initializeForActivation", "()V", false),
    ] {
        contracts.push(serde_json::json!({
            "class": "Lorg/shinkirou/krk2/KrkrHost;", "name": name,
            "signature": signature, "native": native,
        }));
    }
    fs::write(output.join("jni-contract.json"), serde_json::to_vec_pretty(&contracts)?)?;
    Ok(())
}
