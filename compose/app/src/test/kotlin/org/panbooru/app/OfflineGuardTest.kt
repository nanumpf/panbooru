package org.panbooru.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.JUnitCore
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

private const val PROBE = "panbooru.offlineGuardProbe"

/** The offline guard of [OfflineTestApp] reports a network attempt without hiding the test's own failure. */
class OfflineGuardTest {
    @Test
    fun aNetworkAttemptDoesNotHideTheTestsOwnFailure() {
        System.setProperty(PROBE, "on")
        val result = try {
            JUnitCore().run(OfflineGuardProbe::class.java)
        } finally {
            System.clearProperty(PROBE)
        }
        val failure = result.failures.single().exception
        assertEquals("the probe's own failure", failure.message)
        assertTrue(failure.suppressed.joinToString { it.message.orEmpty() }, failure.suppressed.any { "tried to reach the network" in it.message.orEmpty() })
    }

    @Test
    fun aNetworkAttemptAloneFailsTheTest() {
        System.setProperty(PROBE, "on")
        val result = try {
            JUnitCore().run(OfflineGuardPassingProbe::class.java)
        } finally {
            System.clearProperty(PROBE)
        }
        val failure = result.failures.single().exception
        assertTrue(failure.message.orEmpty(), "tried to reach the network: [example.invalid]" in failure.message.orEmpty())
    }
}

/** Run only by [OfflineGuardTest]: a test that tries the network and then fails on its own. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class OfflineGuardProbe {
    @Test
    fun failsAfterANetworkAttempt() {
        assumeTrue(System.getProperty(PROBE) != null)
        runCatching { (RuntimeEnvironment.getApplication() as OfflineTestApp).dns.lookup("example.invalid") }
        throw AssertionError("the probe's own failure")
    }
}

/** Run only by [OfflineGuardTest]: a test that tries the network and otherwise passes. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class OfflineGuardPassingProbe {
    @Test
    fun passesAfterANetworkAttempt() {
        assumeTrue(System.getProperty(PROBE) != null)
        runCatching { (RuntimeEnvironment.getApplication() as OfflineTestApp).dns.lookup("example.invalid") }
    }
}
