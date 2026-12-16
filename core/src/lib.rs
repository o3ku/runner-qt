//! Protocol core for the Qt Runner client.
//!
//! Owns the companion-protocol stack (hub relay, CPace pairing,
//! Noise channel, overview/attach/input) and exposes a small C ABI
//! to the Qt UI. The UI never speaks the wire protocol directly.

use std::ffi::c_char;

/// ABI version of the core<->UI interface.
#[no_mangle]
pub extern "C" fn rq_abi_version() -> u32 {
    1
}

/// Core version string (static, NUL-terminated).
#[no_mangle]
pub extern "C" fn rq_core_version() -> *const c_char {
    concat!(env!("CARGO_PKG_VERSION"), "\0").as_ptr().cast()
}

#[cfg(test)]
mod tests {
    #[test]
    fn abi_version_is_one() {
        assert_eq!(super::rq_abi_version(), 1);
    }
}
