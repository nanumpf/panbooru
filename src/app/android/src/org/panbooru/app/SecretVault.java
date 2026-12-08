package org.panbooru.app;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;

import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.UnrecoverableKeyException;
import java.util.Arrays;

import javax.crypto.AEADBadTagException;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * Secrets for the native SecretStore (src/backend/secretstore_platform.cpp). Each value is
 * encrypted with AES-256-GCM under a key that lives in the Android Keystore and never leaves it;
 * the ciphertext (IV + data, base64) is kept in private SharedPreferences.
 *
 * Called from native code on worker threads, so every method is static and synchronized.
 * get() returns "" when the key is not set and null when it could not be read.
 */
public final class SecretVault {
    private static final String KEYSTORE = "AndroidKeyStore";
    private static final String ALIAS = "panbooru.secrets";
    private static final String PREFS = "panbooru_secrets";
    private static final String TRANSFORM = "AES/GCM/NoPadding";
    private static final int IV_BYTES = 12;
    private static final int TAG_BITS = 128;

    private SecretVault() {}

    public static synchronized boolean set(Context context, String key, String value) {
        try {
            Cipher cipher = Cipher.getInstance(TRANSFORM);
            cipher.init(Cipher.ENCRYPT_MODE, secretKey(true));
            byte[] iv = cipher.getIV();
            byte[] data = cipher.doFinal(value.getBytes(StandardCharsets.UTF_8));
            byte[] blob = new byte[iv.length + data.length];
            System.arraycopy(iv, 0, blob, 0, iv.length);
            System.arraycopy(data, 0, blob, iv.length, data.length);
            return prefs(context).edit()
                    .putString(key, Base64.encodeToString(blob, Base64.NO_WRAP))
                    .commit();
        } catch (Exception e) {
            return false;
        }
    }

    public static synchronized String get(Context context, String key) {
        SharedPreferences prefs = prefs(context);
        String stored = prefs.getString(key, null);
        if (stored == null)
            return "";
        try {
            SecretKey secret = secretKey(false);
            if (secret == null) {
                // The Keystore key is gone (app data restored elsewhere, key invalidated):
                // the ciphertext can never be decrypted again, so it counts as not set.
                prefs.edit().remove(key).commit();
                return "";
            }
            byte[] blob = Base64.decode(stored, Base64.NO_WRAP);
            if (blob.length <= IV_BYTES)
                throw new AEADBadTagException("truncated");
            Cipher cipher = Cipher.getInstance(TRANSFORM);
            cipher.init(Cipher.DECRYPT_MODE, secret,
                    new GCMParameterSpec(TAG_BITS, Arrays.copyOfRange(blob, 0, IV_BYTES)));
            byte[] plain = cipher.doFinal(blob, IV_BYTES, blob.length - IV_BYTES);
            return new String(plain, StandardCharsets.UTF_8);
        } catch (AEADBadTagException | UnrecoverableKeyException | IllegalArgumentException e) {
            // Corrupt or encrypted under another key: unrecoverable, drop it.
            prefs.edit().remove(key).commit();
            return "";
        } catch (Exception e) {
            return null;
        }
    }

    public static synchronized boolean remove(Context context, String key) {
        return prefs(context).edit().remove(key).commit();
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    private static SecretKey secretKey(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance(KEYSTORE);
        store.load(null);
        SecretKey existing = (SecretKey) store.getKey(ALIAS, null);
        if (existing != null || !create)
            return existing;
        KeyGenerator generator =
                KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE);
        generator.init(new KeyGenParameterSpec.Builder(ALIAS,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build());
        return generator.generateKey();
    }
}
