// The app's secrets (this phone's SSH key, DuckDNS's token, a password) are written to its folder only sealed: AES-GCM
// with a key made inside Android's key store, which never gives it out. On another phone, or after the app is
// uninstalled, what was sealed can't be read any more.
package org.cincottash.packrat;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;

import java.security.KeyStore;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

public class Secrets {
    private static final String STORE = "AndroidKeyStore";
    private static final String NAME = "packrat-secrets";
    private static final String CIPHER = "AES/GCM/NoPadding";

    private static SecretKey key() throws Exception {
        KeyStore store = KeyStore.getInstance(STORE);
        store.load(null);
        KeyStore.Entry e = store.getEntry(NAME, null);
        if (e instanceof KeyStore.SecretKeyEntry) return ((KeyStore.SecretKeyEntry) e).getSecretKey();
        KeyGenerator g = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, STORE);
        g.init(new KeyGenParameterSpec.Builder(NAME, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256)
            .build());
        return g.generateKey();
    }

    // The length of the random start value, that value, then the sealed bytes. null: it failed.
    public static byte[] seal(byte[] plain) {
        try {
            Cipher c = Cipher.getInstance(CIPHER);
            c.init(Cipher.ENCRYPT_MODE, key());
            byte[] iv = c.getIV();
            byte[] body = c.doFinal(plain);
            byte[] out = new byte[1 + iv.length + body.length];
            out[0] = (byte) iv.length;
            System.arraycopy(iv, 0, out, 1, iv.length);
            System.arraycopy(body, 0, out, 1 + iv.length, body.length);
            return out;
        } catch (Exception e) {
            Log.w("Packrat", "seal: " + e);
            return null;
        }
    }

    public static byte[] unseal(byte[] sealed) {
        try {
            int n = sealed[0];
            Cipher c = Cipher.getInstance(CIPHER);
            c.init(Cipher.DECRYPT_MODE, key(), new GCMParameterSpec(128, Arrays.copyOfRange(sealed, 1, 1 + n)));
            return c.doFinal(sealed, 1 + n, sealed.length - 1 - n);
        } catch (Exception e) {
            Log.w("Packrat", "unseal: " + e);
            return null;
        }
    }
}
