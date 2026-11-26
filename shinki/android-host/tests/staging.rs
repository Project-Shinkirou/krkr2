use shinki_krkr2_android_host::{ACTIVITY_ADAPTER_CLASS, stage};
use std::{error::Error, fs};

#[test]
#[ignore = "requires the pinned Cocos archive or network access"]
fn stages_pinned_android_host_assets() -> Result<(), Box<dyn Error>> {
    let output = tempfile::tempdir()?;
    let root = output.path();
    stage(root)?;

    let adapter = format!("java/{}.java", ACTIVITY_ADAPTER_CLASS.replace('.', "/"));
    assert_eq!(
        fs::read(root.join(adapter))?,
        include_bytes!("../../android/AndroidActivityAdapter.java"),
    );

    let helper = fs::read_to_string(root.join("java/org/kr2rc2dx/lib/Cocos2dxHelper.java"))?;
    assert!(helper.contains("package org.kr2rc2dx.lib;"));
    assert!(helper.contains("org.shinkirou.krk2.KrkrHost.requestExit();"));
    assert!(!helper.contains("Cocos2dxActivity"));

    let aidl = fs::read_to_string(root.join("java/com/krkr2xx/gameservice/IGameTuningService.aidl"))?;
    assert!(aidl.contains("package com.krkr2xx.gameservice;"));
    assert!(fs::read(root.join("libs/com.android.vending.expansion.zipfile.jar"))?.starts_with(b"PK\x03\x04"));
    for name in [
        "LICENSE_cocos2d-x.txt",
        "LICENSE_cocosdenshion.txt",
        "LICENSE_com.android.vending.expansion.zipfile.txt",
    ] {
        assert!(!fs::read(root.join("licenses").join(name))?.is_empty());
    }

    let contract: Vec<serde_json::Value> =
        serde_json::from_reader(fs::File::open(root.join("jni-contract.json"))?)?;
    assert!(contract.iter().any(|entry| entry == &serde_json::json!({
        "class": "Lorg/shinkirou/krk2/KrkrHost;",
        "name": "nativeRequestExit",
        "signature": "()V",
        "native": true,
    })));
    Ok(())
}
