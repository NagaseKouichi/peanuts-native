package dev.peanuts.online;

import java.math.BigInteger;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;

/**
 * Ed25519 signature check (RFC 8032, 5.1.7), for Nextendo's signed game catalog. Android has no Ed25519 in its provider before Android 14 and the app runs from
 * Android 12, so the check is here: plain Java on BigInteger, slow and simple. It runs once a day on a few kilobytes. It only verifies: there is no key here
 * to sign with. Plain Java, for the JVM test (checked against the JDK's own Ed25519).
 */
public final class Ed25519 {
    private Ed25519() {}

    private static final BigInteger P = BigInteger.ONE.shiftLeft(255).subtract(BigInteger.valueOf(19));
    private static final BigInteger L = BigInteger.ONE.shiftLeft(252).add(new BigInteger("27742317777372353535851937790883648493"));
    private static final BigInteger D = BigInteger.valueOf(-121665).multiply(BigInteger.valueOf(121666).modInverse(P)).mod(P);
    private static final BigInteger I = BigInteger.valueOf(2).modPow(P.subtract(BigInteger.ONE).shiftRight(2), P);   // a square root of -1
    private static final BigInteger[] B;
    static {
        BigInteger y = BigInteger.valueOf(4).multiply(BigInteger.valueOf(5).modInverse(P)).mod(P);
        B = new BigInteger[] {x(y, false), y};
    }

    /** Whether sig (64 bytes) is key's (32 bytes) signature of msg. Anything malformed is false, never an exception */
    public static boolean verify(byte[] key, byte[] msg, byte[] sig) {
        if (key == null || sig == null || msg == null || key.length != 32 || sig.length != 64) return false;
        BigInteger[] a = decode(key), r = decode(Arrays.copyOfRange(sig, 0, 32));
        if (a == null || r == null) return false;
        BigInteger s = little(Arrays.copyOfRange(sig, 32, 64));
        if (s.compareTo(L) >= 0) return false;
        byte[] h;
        try {
            MessageDigest sha = MessageDigest.getInstance("SHA-512");
            sha.update(sig, 0, 32);
            sha.update(key);
            sha.update(msg);
            h = sha.digest();
        } catch (NoSuchAlgorithmException e) {
            return false;
        }
        BigInteger k = little(h).mod(L);
        return Arrays.equals(encode(times(B, s)), encode(add(r, times(a, k))));
    }

    // ---- the curve -x^2 + y^2 = 1 + d x^2 y^2 over GF(2^255 - 19), affine points {x, y} ----

    private static BigInteger[] add(BigInteger[] p, BigInteger[] q) {
        BigInteger xy = p[0].multiply(q[0]).multiply(p[1]).multiply(q[1]).mod(P).multiply(D).mod(P);
        BigInteger x = p[0].multiply(q[1]).add(p[1].multiply(q[0])).multiply(BigInteger.ONE.add(xy).modInverse(P)).mod(P);
        BigInteger y = p[1].multiply(q[1]).add(p[0].multiply(q[0])).multiply(BigInteger.ONE.subtract(xy).mod(P).modInverse(P)).mod(P);
        return new BigInteger[] {x, y};
    }

    private static BigInteger[] times(BigInteger[] p, BigInteger n) {
        BigInteger[] out = {BigInteger.ZERO, BigInteger.ONE};   // the neutral point
        for (int i = n.bitLength() - 1; i >= 0; i--) {
            out = add(out, out);
            if (n.testBit(i)) out = add(out, p);
        }
        return out;
    }

    /** x for y, with the sign bit; null when no such point (also caught by the callers' decode) */
    private static BigInteger x(BigInteger y, boolean odd) {
        BigInteger yy = y.multiply(y).mod(P);
        BigInteger u = yy.subtract(BigInteger.ONE).mod(P), v = D.multiply(yy).add(BigInteger.ONE).mod(P);
        BigInteger xx = u.multiply(v.modInverse(P)).mod(P);
        BigInteger x = xx.modPow(P.add(BigInteger.valueOf(3)).shiftRight(3), P);
        if (!x.multiply(x).mod(P).equals(xx)) x = x.multiply(I).mod(P);
        if (!x.multiply(x).mod(P).equals(xx)) return null;
        if (x.signum() == 0 && odd) return null;
        if (x.testBit(0) != odd) x = P.subtract(x);
        return x;
    }

    private static BigInteger[] decode(byte[] b) {
        byte[] c = b.clone();
        boolean odd = (c[31] & 0x80) != 0;
        c[31] &= 0x7f;
        BigInteger y = little(c);
        if (y.compareTo(P) >= 0) return null;
        BigInteger x = x(y, odd);
        return x == null ? null : new BigInteger[] {x, y};
    }

    private static byte[] encode(BigInteger[] p) {
        byte[] out = new byte[32], be = p[1].toByteArray();
        for (int i = 0; i < 32 && i < be.length; i++) out[i] = be[be.length - 1 - i];
        if (p[0].testBit(0)) out[31] |= (byte) 0x80;
        return out;
    }

    private static BigInteger little(byte[] b) {
        byte[] be = new byte[b.length + 1];
        for (int i = 0; i < b.length; i++) be[b.length - i] = b[i];
        return new BigInteger(be);
    }
}
