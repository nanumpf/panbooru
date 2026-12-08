package org.panbooru.backend

import android.content.Context
import android.content.SharedPreferences
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import java.security.KeyStore
import java.security.UnrecoverableKeyException
import javax.crypto.AEADBadTagException
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * Secrets encrypted with AES-256-GCM under a key that lives in the Android Keystore and never
 * leaves it; the ciphertext (IV + data, base64) is kept in private SharedPreferences. A port of
 * src/app/android/src/org/panbooru/app/SecretVault.java. Thread-safe.
 */
class SecretVault(context: Context) : Secrets {
    private val prefs: SharedPreferences = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    @Synchronized
    override fun set(key: String, value: String): Boolean = try {
        val cipher = Cipher.getInstance(TRANSFORM)
        cipher.init(Cipher.ENCRYPT_MODE, secretKey(create = true))
        val blob = cipher.iv + cipher.doFinal(value.toByteArray(Charsets.UTF_8))
        prefs.edit().putString(key, Base64.encodeToString(blob, Base64.NO_WRAP)).commit()
    } catch (e: Exception) {
        false
    }

    @Synchronized
    override fun get(key: String): String? {
        val stored = prefs.getString(key, null) ?: return ""
        return try {
            // The Keystore key is gone (data restored elsewhere, key invalidated): the
            // ciphertext can never be decrypted again, so it counts as not set.
            val secret = secretKey(create = false) ?: run { remove(key); return "" }
            val blob = Base64.decode(stored, Base64.NO_WRAP)
            if (blob.size <= IV_BYTES) throw AEADBadTagException("truncated")
            val cipher = Cipher.getInstance(TRANSFORM)
            cipher.init(Cipher.DECRYPT_MODE, secret, GCMParameterSpec(TAG_BITS, blob.copyOfRange(0, IV_BYTES)))
            String(cipher.doFinal(blob, IV_BYTES, blob.size - IV_BYTES), Charsets.UTF_8)
        } catch (e: AEADBadTagException) {
            remove(key); "" // corrupt or encrypted under another key: unrecoverable
        } catch (e: UnrecoverableKeyException) {
            remove(key); ""
        } catch (e: IllegalArgumentException) {
            remove(key); ""
        } catch (e: Exception) {
            null
        }
    }

    @Synchronized
    override fun remove(key: String) {
        prefs.edit().remove(key).commit()
    }

    private fun secretKey(create: Boolean): SecretKey? {
        val store = KeyStore.getInstance(KEYSTORE).apply { load(null) }
        (store.getKey(ALIAS, null) as SecretKey?)?.let { return it }
        if (!create) return null
        val generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE)
        generator.init(
            KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build(),
        )
        return generator.generateKey()
    }

    private companion object {
        const val KEYSTORE = "AndroidKeyStore"
        const val ALIAS = "panbooru.secrets"
        const val PREFS = "panbooru_secrets"
        const val TRANSFORM = "AES/GCM/NoPadding"
        const val IV_BYTES = 12
        const val TAG_BITS = 128
    }
}
