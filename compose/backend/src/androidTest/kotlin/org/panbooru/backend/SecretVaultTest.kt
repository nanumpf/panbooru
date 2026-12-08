package org.panbooru.backend

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class SecretVaultTest {
    private val vault = SecretVault(InstrumentationRegistry.getInstrumentation().targetContext)

    @Test
    fun setThenGetRoundTrips() {
        assertTrue(vault.set("test.key", "value-ä-123"))
        assertEquals("value-ä-123", vault.get("test.key"))
        vault.remove("test.key")
    }

    @Test
    fun unsetKeyIsEmpty() {
        vault.remove("test.unset")
        assertEquals("", vault.get("test.unset"))
    }
}
