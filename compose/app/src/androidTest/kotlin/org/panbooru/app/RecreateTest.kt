package org.panbooru.app

import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class RecreateTest {
    @get:Rule val rule = createAndroidComposeRule<MainActivity>()

    /** Rotation, theme or window changes recreate the activity; the open screen must survive. */
    @Test
    fun screenStackSurvivesRecreation() {
        rule.onNodeWithContentDescription("Open navigation").performClick()
        rule.onNodeWithText("Settings").performClick()
        rule.onNodeWithText("Gelbooru connection").assertExists()
        rule.activityRule.scenario.recreate()
        rule.onNodeWithText("Gelbooru connection").assertExists()
    }
}
