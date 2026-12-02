// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv3 or any later version
// Refer to the LICENSE.txt file included.

package org.citra.citra_emu.display

import android.content.Context
import android.os.Build
import android.view.WindowManager
import org.citra.citra_emu.NativeLibrary
import org.citra.citra_emu.R
import org.citra.citra_emu.features.settings.model.BooleanSetting
import org.citra.citra_emu.features.settings.model.CitraSettings
import org.citra.citra_emu.features.settings.model.IntListSetting
import org.citra.citra_emu.features.settings.model.IntSetting
import org.citra.citra_emu.features.settings.utils.SettingsFile
import org.citra.citra_emu.utils.EmulationMenuSettings

class ScreenAdjustmentUtil(private val context: Context, private val windowManager: WindowManager) {
    fun swapScreen() {
        val isEnabled = !EmulationMenuSettings.swapScreens
        val displayRotation = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            context.display.rotation
        } else {
            @Suppress("DEPRECATION")
            windowManager.defaultDisplay.rotation
        }
        EmulationMenuSettings.swapScreens = isEnabled
        NativeLibrary.swapScreens(
            isEnabled,
            displayRotation
        )
        CitraSettings.activeSettings.setByCurrentState(BooleanSetting.SWAP_SCREEN, isEnabled)
        SettingsFile.saveSetting(BooleanSetting.SWAP_SCREEN, CitraSettings.activeSettings)
    }

    fun cycleLayouts() {
        val landscapeLayoutsToCycle = CitraSettings.activeSettings.get(
            IntListSetting.LAYOUTS_TO_CYCLE
        )
        val landscapeValues =
            if (landscapeLayoutsToCycle.isNotEmpty()) {
                landscapeLayoutsToCycle.toIntArray()
            } else {
                context.resources.getIntArray(
                    R.array.landscapeValues
                )
            }
        val portraitValues = context.resources.getIntArray(R.array.portraitValues)

        if (NativeLibrary.isPortraitMode()) {
            val currentLayout = CitraSettings.activeSettings.get(IntSetting.PORTRAIT_SCREEN_LAYOUT)
            val pos = portraitValues.indexOf(currentLayout)
            val layoutOption = portraitValues[(pos + 1) % portraitValues.size]
            changePortraitOrientation(layoutOption)
        } else {
            val currentLayout = CitraSettings.activeSettings.get(IntSetting.SCREEN_LAYOUT)
            val pos = landscapeValues.indexOf(currentLayout)
            val layoutOption = landscapeValues[(pos + 1) % landscapeValues.size]
            changeScreenOrientation(layoutOption)
        }
    }

    fun changePortraitOrientation(layoutOption: Int) {
        CitraSettings.activeSettings.setByCurrentState(
            IntSetting.PORTRAIT_SCREEN_LAYOUT,
            layoutOption
        )
        SettingsFile.saveSetting(IntSetting.PORTRAIT_SCREEN_LAYOUT, CitraSettings.activeSettings)
        NativeLibrary.reloadSettings()
        NativeLibrary.updateFramebuffer(NativeLibrary.isPortraitMode())
    }

    fun changeScreenOrientation(layoutOption: Int) {
        CitraSettings.activeSettings.setByCurrentState(IntSetting.SCREEN_LAYOUT, layoutOption)
        SettingsFile.saveSetting(IntSetting.SCREEN_LAYOUT, CitraSettings.activeSettings)
        NativeLibrary.reloadSettings()
        NativeLibrary.updateFramebuffer(NativeLibrary.isPortraitMode())
    }

    // ff-bgm1x: 화면 배치 편집기용. 지금 저장된 사용자 배치 (x, y, 너비, 높이) 를 위·아래 화면 순서로 돌려준다
    fun customLayout(portrait: Boolean): Pair<IntArray, IntArray> {
        val s = customLayoutSettings(portrait)
        val v = s.map { CitraSettings.activeSettings.get(it) }
        return intArrayOf(v[0], v[1], v[2], v[3]) to intArrayOf(v[4], v[5], v[6], v[7])
    }

    // ff-bgm1x: 편집기에서 정한 사용자 배치를 저장하고, 배치를 '사용자 지정' 으로 바꿔 바로 적용한다
    fun applyCustomLayout(portrait: Boolean, top: IntArray, bottom: IntArray) {
        val s = customLayoutSettings(portrait)
        val values = top + bottom
        for (i in s.indices) {
            CitraSettings.activeSettings.setByCurrentState(s[i], values[i].coerceAtLeast(0))
            SettingsFile.saveSetting(s[i], CitraSettings.activeSettings)
        }
        if (portrait) {
            changePortraitOrientation(PortraitScreenLayout.CUSTOM_PORTRAIT_LAYOUT.int)
        } else {
            changeScreenOrientation(ScreenLayout.CUSTOM_LAYOUT.int)
        }
    }

    private fun customLayoutSettings(portrait: Boolean): List<IntSetting> =
        if (portrait) {
            listOf(
                IntSetting.PORTRAIT_TOP_X, IntSetting.PORTRAIT_TOP_Y,
                IntSetting.PORTRAIT_TOP_WIDTH, IntSetting.PORTRAIT_TOP_HEIGHT,
                IntSetting.PORTRAIT_BOTTOM_X, IntSetting.PORTRAIT_BOTTOM_Y,
                IntSetting.PORTRAIT_BOTTOM_WIDTH, IntSetting.PORTRAIT_BOTTOM_HEIGHT
            )
        } else {
            listOf(
                IntSetting.LANDSCAPE_TOP_X, IntSetting.LANDSCAPE_TOP_Y,
                IntSetting.LANDSCAPE_TOP_WIDTH, IntSetting.LANDSCAPE_TOP_HEIGHT,
                IntSetting.LANDSCAPE_BOTTOM_X, IntSetting.LANDSCAPE_BOTTOM_Y,
                IntSetting.LANDSCAPE_BOTTOM_WIDTH, IntSetting.LANDSCAPE_BOTTOM_HEIGHT
            )
        }

    fun changeSecondaryOrientation(layoutOption: Int) {
        CitraSettings.activeSettings.setByCurrentState(
            IntSetting.SECONDARY_DISPLAY_LAYOUT,
            layoutOption
        )
        SettingsFile.saveSetting(IntSetting.SECONDARY_DISPLAY_LAYOUT, CitraSettings.activeSettings)
        NativeLibrary.reloadSettings()
        NativeLibrary.updateFramebuffer(NativeLibrary.isPortraitMode())
    }

    fun enableSecondaryDisplay(layoutOption: Int) {
        CitraSettings.activeSettings.setByCurrentState(
            BooleanSetting.ENABLE_SECONDARY_DISPLAY,
            true
        )
        SettingsFile.saveSetting(
            BooleanSetting.ENABLE_SECONDARY_DISPLAY,
            CitraSettings.activeSettings
        )
        changeSecondaryOrientation(layoutOption)
    }

    fun disableSecondaryDisplay() {
        CitraSettings.activeSettings.setByCurrentState(
            BooleanSetting.ENABLE_SECONDARY_DISPLAY,
            false
        )
        SettingsFile.saveSetting(
            BooleanSetting.ENABLE_SECONDARY_DISPLAY,
            CitraSettings.activeSettings
        )
    }

    fun toggleScreenUpright() {
        val uprightBoolean = CitraSettings.activeSettings.get(BooleanSetting.UPRIGHT_SCREEN)
        CitraSettings.activeSettings.setByCurrentState(
            BooleanSetting.UPRIGHT_SCREEN,
            !uprightBoolean
        )
        SettingsFile.saveSetting(BooleanSetting.UPRIGHT_SCREEN, CitraSettings.activeSettings)
        NativeLibrary.reloadSettings()
        NativeLibrary.updateFramebuffer(NativeLibrary.isPortraitMode())
    }
}
