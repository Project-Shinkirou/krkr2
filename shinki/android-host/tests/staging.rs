use std::{error::Error, fs};

#[test]
fn stage_private_sdl_and_manager_adapter() -> Result<(), Box<dyn Error>> {
    let dir = tempfile::tempdir()?;
    let root = dir.path();
    shinki_krkr2_android_host::stage(root)?;
    let activity = fs::read_to_string(root.join("java/org/krkrsd/app/SDLActivity.java"))?;
    assert!(activity.contains("package org.krkrsd.app;"));
    assert!(!activity.contains("org.libsdl.app"));
    let bridge = fs::read_to_string(root.join("java/org/shinkirou/krk2/KrkrHost.java"))?;
    assert!(bridge.contains("SDL.setupJNI()"));
    assert!(root.join("licenses/SDL-LICENSE.txt").is_file());
    assert_eq!(fs::read(root.join("java/org/shinkirou/krk2/AndroidActivityAdapter.java"))?,
               include_bytes!("../../android/AndroidActivityAdapter.java"));
    let contracts: serde_json::Value = serde_json::from_slice(&fs::read(root.join("jni-contract.json"))?)?;
    assert!(contracts.as_array().unwrap().iter().any(|c| c["name"] == "bindSDL" && c["native"] == true));
    Ok(())
}
