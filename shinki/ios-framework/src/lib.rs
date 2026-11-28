//! Unsigned Framework input; the private KrKr2 archive is linked in this fork.

#[cfg(not(target_os = "ios"))]
compile_error!("the KrKr2 Framework input requires an iOS target");

/// # Safety
/// The ABI caller supplies a valid writable query output pointer.
#[cfg(target_os = "ios")]
#[unsafe(no_mangle)]
pub unsafe extern "C" fn shinki_emu_query(
    version: u32,
    output: *mut *const shinki_emu_abi::CoreApi,
) -> shinki_emu_abi::Status {
    unsafe { shinki_emu_krkr2::query(version, output) }
}
