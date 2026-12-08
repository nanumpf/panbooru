package org.panbooru.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.panbooru.app.shell.AppNavigator
import org.panbooru.app.shell.Screen

class AppNavigatorTest {
    @Test
    fun startsAtExploreAndPopsBack() {
        val nav = AppNavigator()
        assertEquals(listOf(Screen.Explore), nav.stack.value)
        nav.push(Screen.Viewer(3))
        nav.push(Screen.Settings)
        assertTrue(nav.pop())
        assertEquals(Screen.Viewer(3), nav.stack.value.last())
        assertTrue(nav.pop())
        assertFalse("back at the root leaves the app", nav.pop())
        assertEquals(listOf(Screen.Explore), nav.stack.value)
    }

    @Test
    fun drawerDestinationReplacesStack() {
        val nav = AppNavigator()
        nav.push(Screen.Viewer(1))
        nav.navigateTo(Screen.Settings)
        assertEquals(listOf(Screen.Explore, Screen.Settings), nav.stack.value)
        nav.navigateTo(Screen.Explore)
        assertEquals(listOf(Screen.Explore), nav.stack.value)
    }
}
