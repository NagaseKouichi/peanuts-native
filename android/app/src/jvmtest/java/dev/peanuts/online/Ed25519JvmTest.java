package dev.peanuts.online;

import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.Signature;
import java.util.Arrays;
import java.util.Random;

/** Ed25519.verify against the JDK's own Ed25519 (random keys and messages, each signature and a broken copy of it) and RFC 8032's first test vector */
public final class Ed25519JvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static byte[] hex(String s) {
        byte[] b = new byte[s.length() / 2];
        for (int i = 0; i < b.length; i++) b[i] = (byte) Integer.parseInt(s.substring(2 * i, 2 * i + 2), 16);
        return b;
    }

    public static void main(String[] args) throws Exception {
        // RFC 8032, 7.1, TEST 1 (an empty message)
        byte[] pk = hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
        byte[] sig = hex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
        check(Ed25519.verify(pk, new byte[0], sig), "RFC 8032 test 1");
        check(!Ed25519.verify(pk, new byte[] {0}, sig), "RFC 8032 test 1, another message");

        KeyPairGenerator g = KeyPairGenerator.getInstance("Ed25519");
        Random r = new Random(20261206);
        for (int round = 0; round < 12; round++) {
            KeyPair kp = g.generateKeyPair();
            byte[] spki = kp.getPublic().getEncoded();
            byte[] key = Arrays.copyOfRange(spki, spki.length - 32, spki.length);   // X.509 SubjectPublicKeyInfo: the raw key is its last 32 bytes
            byte[] msg = new byte[r.nextInt(3000)];
            r.nextBytes(msg);
            Signature s = Signature.getInstance("Ed25519");
            s.initSign(kp.getPrivate());
            s.update(msg);
            byte[] good = s.sign();
            check(Ed25519.verify(key, msg, good), "the JDK's signature checks, round " + round);
            byte[] bad = good.clone();
            bad[r.nextInt(64)] ^= (byte) (1 << r.nextInt(8));
            check(!Ed25519.verify(key, msg, bad), "a changed signature does not, round " + round);
            if (msg.length > 0) {
                byte[] m2 = msg.clone();
                m2[r.nextInt(m2.length)] ^= 1;
                check(!Ed25519.verify(key, m2, good), "a changed message does not, round " + round);
            }
            byte[] k2 = key.clone();
            k2[0] ^= 1;
            check(!Ed25519.verify(k2, msg, good), "another key does not, round " + round);
        }
        check(!Ed25519.verify(new byte[31], new byte[0], new byte[64]) && !Ed25519.verify(pk, new byte[0], new byte[63]) && !Ed25519.verify(null, null, null),
                "malformed: false, no exception");
        byte[] high = sig.clone();
        high[63] = (byte) 0xff;   // S above the group order
        check(!Ed25519.verify(pk, new byte[0], high), "S out of range");
        System.out.println("ok");
    }
}
