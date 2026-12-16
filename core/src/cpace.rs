//! CPace draft-irtf-cfrg-cpace-21, CPACE-RISTR255-SHA512,
//! initiator-responder. PRS = PIN, CI = "runner-pair-v1", AD empty.
//! Port of RunnerCore/Cpace.swift (iOS client), which mirrors
//! upstream crates/runner-core/src/companion/channel/cpace.rs.
use curve25519_dalek::ristretto::{CompressedRistretto, RistrettoPoint};
use curve25519_dalek::scalar::Scalar;
use sha2::{Digest, Sha512};

fn lv(fields: &[&[u8]]) -> Vec<u8> {
    let mut out = Vec::new();
    for f in fields {
        let mut len = f.len();
        loop {
            out.push((len & 127) as u8 | if len >= 128 { 128 } else { 0 });
            len >>= 7;
            if len == 0 { break; }
        }
        out.extend_from_slice(f);
    }
    out
}

fn generator(prs: &[u8], ci: &[u8], sid: &[u8]) -> RistrettoPoint {
    let dsi = b"CPaceRistretto255";
    let prefix_len = lv(&[dsi, prs]).len();
    let padding = vec![0u8; 127usize.saturating_sub(prefix_len)];
    let hash = Sha512::digest(lv(&[dsi, prs, &padding, ci, sid]));
    RistrettoPoint::from_uniform_bytes(&hash.into())
}

pub struct Cpace {
    pub share: [u8; 32],
    scalar: Scalar,
}

impl Cpace {
    pub fn new(prs: &[u8], ci: &[u8], sid: &[u8], scalar_source: &[u8; 32]) -> Result<Self, ()> {
        let mut source = *scalar_source;
        source[31] &= 15;
        let scalar = Scalar::from_bytes_mod_order(source);
        if scalar == Scalar::ZERO { return Err(()); }
        let share = (generator(prs, ci, sid) * scalar).compress().to_bytes();
        Ok(Self { share, scalar })
    }

    pub fn isk(&self, peer_share: &[u8; 32], sid: &[u8], initiator: bool) -> Result<[u8; 64], ()> {
        let peer = CompressedRistretto(*peer_share).decompress().ok_or(())?;
        let k = peer * self.scalar;
        if k == RistrettoPoint::default() { return Err(()); }
        let k = k.compress().to_bytes();
        let (a, b) = if initiator { (&self.share, peer_share) } else { (peer_share, &self.share) };
        let mut input = lv(&[b"CPaceRistretto255_ISK", sid, &k]);
        input.extend(lv(&[a, b"", b, b""]));
        Ok(Sha512::digest(input).into())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn hex(s: &str) -> Vec<u8> {
        (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect()
    }
    fn hexs(b: &[u8]) -> String { b.iter().map(|x| format!("{x:02x}")).collect() }
    // draft-irtf-cfrg-cpace-21 appendix B.3 (same vectors as iOS VectorTests)
    #[test]
    fn appendix_b3() {
        let prs = hex("50617373776f7264");
        let ci = hex("0b415f696e69746961746f720b425f726573706f6e646572");
        let sid = hex("7e4b4791d6a8ef019b936c79fb7f2c57");
        let ya: [u8; 32] = hex("da3d23700a9e5699258aef94dc060dfda5ebb61f02a5ea77fad53f4ff0976d08").try_into().unwrap();
        let yb: [u8; 32] = hex("d2316b454718c35362d83d69df6320f38578ed5984651435e2949762d900b80d").try_into().unwrap();
        let a = Cpace::new(&prs, &ci, &sid, &ya).unwrap();
        let b = Cpace::new(&prs, &ci, &sid, &yb).unwrap();
        assert_eq!(hexs(&a.share), "d6bac480f2c386c394efc7c47adb9925dcd2630b64f240c50f8d0eec482b9157");
        assert_eq!(hexs(&b.share), "3ea7e0b19560d7c0b0f5734f63b955286dfa8232b5ebe63324e2d9e7433f7258");
        // ISK here uses empty AD (Runner profile), so only symmetry is checked;
        // the draft vector's isk uses ADa/ADb.
        assert_eq!(a.isk(&b.share, &sid, true).unwrap(), b.isk(&a.share, &sid, false).unwrap());
        for bad in ["2b3c6b8c4f3800e7aef6864025b4ed79bd599117e427c41bd47d93d654b4a51c",
                    "0000000000000000000000000000000000000000000000000000000000000000"] {
            let p: [u8; 32] = hex(bad).try_into().unwrap();
            assert!(a.isk(&p, &sid, true).is_err());
        }
        assert!(Cpace::new(b"123456", b"", b"", &[0u8; 32]).is_err());
    }
}
