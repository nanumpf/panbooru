package org.panbooru.app

import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.app.settings.SettingsScreen
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag

private class FakeSource(var validateResult: SourceResult<Unit>) : Source {
    val validated = mutableListOf<Pair<String, String>>()
    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> = SourceResult.Ok(SearchPage(emptyList(), null))
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> {
        validated += userId to apiKey
        return validateResult
    }
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
}

@RunWith(AndroidJUnit4::class)
class SettingsScreenTest {
    @get:Rule val rule = createComposeRule()

    private fun show(source: Source, configured: Boolean = false) = rule.setContent {
        PanbooruTheme {
            SettingsScreen(
                source = source,
                credentialsConfigured = configured,
                rowHeight = 190,
                onRowHeight = {},
                searchBarPosition = SearchBarPosition.Bottom,
                onSearchBarPosition = {},
            )
        }
    }

    @Test
    fun validateShowsResult() {
        val source = FakeSource(SourceResult.Failure(SourceResult.Reason.Auth, "Gelbooru rejected the credentials"))
        show(source)
        rule.onNodeWithTag("validate").assertIsNotEnabled()
        rule.onNodeWithTag("userId").performTextInput("12345")
        rule.onNodeWithTag("apiKey").performTextInput("abcdef")
        rule.onNodeWithTag("validate").assertIsEnabled().performClick()
        rule.onNodeWithText("Gelbooru rejected the credentials").assertExists()
        assertEquals(listOf("12345" to "abcdef"), source.validated)
    }

    @Test
    fun failureKeepsSavedCredentials() {
        show(FakeSource(SourceResult.Failure(SourceResult.Reason.Auth, "Gelbooru rejected the credentials")), configured = true)
        rule.onNodeWithTag("userId").performTextInput("1")
        rule.onNodeWithTag("apiKey").performTextInput("k")
        rule.onNodeWithTag("validate").performClick()
        rule.onNodeWithText("Gelbooru rejected the credentials. The saved credentials were kept.").assertExists()
    }

    @Test
    fun successClearsFields() {
        show(FakeSource(SourceResult.Ok(Unit)))
        rule.onNodeWithTag("userId").performTextInput("12345")
        rule.onNodeWithTag("apiKey").performTextInput("abcdef")
        rule.onNodeWithTag("validate").performClick()
        rule.onNodeWithText("Credentials saved").assertExists()
        rule.onNodeWithTag("validate").assertIsNotEnabled()
    }

    @Test
    fun pastedCredentialStringFillsBoth() {
        val source = FakeSource(SourceResult.Ok(Unit))
        show(source)
        rule.onNodeWithTag("apiKey").performTextInput("&api_key=abcdef0123&user_id=777")
        rule.onNodeWithTag("validate").performClick()
        assertEquals(listOf("777" to "abcdef0123"), source.validated)
    }

    @Test
    fun apiKeyFieldIsMasked() {
        show(FakeSource(SourceResult.Ok(Unit)))
        rule.onNodeWithTag("apiKey").assert(SemanticsMatcher.keyIsDefined(SemanticsProperties.Password))
    }
}
