package org.panbooru.app;

import android.content.Context;
import android.os.Bundle;
import android.system.Os;
import android.view.accessibility.AccessibilityManager;

import org.qtproject.qt.android.bindings.QtActivity;

public class PanbooruActivity extends QtActivity
{
    @Override
    public void onCreate(Bundle savedInstanceState)
    {
        limitAccessibilityToScreenReaders();
        super.onCreate(savedInstanceState);
    }

    // Qt turns its accessibility bridge on whenever any accessibility service is enabled
    // (password managers, automation apps, launchers), not only for screen readers. The bridge
    // then answers node queries on this main thread with blocking calls into the Qt thread,
    // which stalls touch delivery for over a second while the gallery flings. Keep it only for
    // screen readers (touch exploration, e.g. TalkBack). Qt reads the variable whenever the
    // accessibility state changes, so it is decided once, before Qt starts.
    private void limitAccessibilityToScreenReaders()
    {
        AccessibilityManager manager =
            (AccessibilityManager) getSystemService(Context.ACCESSIBILITY_SERVICE);
        if (manager == null || manager.isTouchExplorationEnabled())
            return;
        try {
            Os.setenv("QT_ANDROID_DISABLE_ACCESSIBILITY", "1", true);
        } catch (Exception e) {
            // Leave Qt's default behaviour.
        }
    }
}
