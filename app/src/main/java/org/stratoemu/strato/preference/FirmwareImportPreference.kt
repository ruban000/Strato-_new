/*
 * SPDX-License-Identifier: MPL-2.0
 * Copyright © 2023 Strato Team and Contributors (https://github.com/strato-emu/)
 */

package org.stratoemu.strato.preference

import android.content.Context
import android.util.AttributeSet
import android.os.Handler
import android.os.Looper
import android.util.Log
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.preference.Preference
import androidx.preference.PreferenceManager
import androidx.preference.Preference.SummaryProvider
import com.google.android.material.snackbar.Snackbar
import org.stratoemu.strato.R
import org.stratoemu.strato.fragments.IndeterminateProgressDialogFragment
import org.stratoemu.strato.getPublicFilesDir
import org.stratoemu.strato.settings.SettingsActivity
import org.stratoemu.strato.utils.ZipUtils
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import java.io.File
import java.io.FilenameFilter
import java.io.IOException

class FirmwareImportPreference @JvmOverloads constructor(context : Context, attrs : AttributeSet? = null, defStyleAttr : Int = androidx.preference.R.attr.preferenceStyle) : Preference(context, attrs, defStyleAttr) {
    private class Firmware(val valid : Boolean, val version : String)

    private val firmwarePath = File(context.getPublicFilesDir().canonicalPath + "/switch/nand/system/Contents/registered/")
    private val keysPath = "${context.filesDir.canonicalPath}/keys/"
    private val fontsPath = "${context.getPublicFilesDir().canonicalPath}/fonts/"

    private val documentPicker = (context as ComponentActivity).registerForActivityResult(ActivityResultContracts.OpenDocument()) {
        it?.let { uri ->
            val cacheFirmwareDir = File("${context.cacheDir.path}/registered/")

            val task : () -> Unit = {
                var messageToShow = R.string.error

                try {
                    // Keep the content URI stream on the worker thread and always close it.
                    val inputZip = context.contentResolver.openInputStream(uri)
                        ?: throw IOException("Unable to open selected firmware archive")
                    inputZip.use { ZipUtils.unzip(it, cacheFirmwareDir) }

                    val firmware = isFirmwareValid(cacheFirmwareDir)
                    if (!firmware.valid) {
                        messageToShow = R.string.import_firmware_invalid_contents
                    } else {
                        // Copy only after validation, preserving the currently installed firmware
                        // until the new archive has passed validation.
                        val newFirmwareDir = File("${context.cacheDir.path}/registered-install/")
                        newFirmwareDir.deleteRecursively()
                        cacheFirmwareDir.copyRecursively(newFirmwareDir, true)
                        if (!firmwarePath.exists() && !firmwarePath.mkdirs()) {
                            throw IOException("Unable to create firmware installation directory")
                        }
                        newFirmwareDir.copyRecursively(firmwarePath, true)
                        newFirmwareDir.deleteRecursively()

                        persistString(firmware.version)
                        // The version record is optional for installation; never let an optional
                        // metadata extraction failure roll back a valid firmware import.
                        try {
                            val firmwareRecord = fetchFirmwareVersionRecord(cacheFirmwareDir.path, keysPath)
                            PreferenceManager.getDefaultSharedPreferences(context).edit()
                                .putString("firmware_record", firmwareRecord.takeIf { it.length == 0x200 } ?: "")
                                .apply()
                        } catch (e : Exception) {
                            Log.w("FirmwareImport", "Could not extract firmware version record", e)
                        }
                        try {
                            extractFonts(firmwarePath.path, keysPath, fontsPath)
                        } catch (e : Exception) {
                            Log.w("FirmwareImport", "Could not extract firmware fonts", e)
                        }
                        CoroutineScope(Dispatchers.Main).launch {
                            notifyChanged()
                        }
                        messageToShow = R.string.import_firmware_success
                    }
                } catch (e : Exception) {
                    Log.e("FirmwareImport", "Firmware installation failed", e)
                    messageToShow = R.string.error
                } finally {
                    cacheFirmwareDir.deleteRecursively()
                }

                // TaskViewModel executes this task on Dispatchers.IO. UI notifications must run
                // on the main thread or Android may terminate the activity.
                Handler(Looper.getMainLooper()).post {
                    Snackbar.make((context as SettingsActivity).binding.root, messageToShow, Snackbar.LENGTH_LONG).show()
                }
            }

            IndeterminateProgressDialogFragment.newInstance(context as SettingsActivity, R.string.import_firmware_in_progress, task)
                .show(context.supportFragmentManager, IndeterminateProgressDialogFragment.TAG)
        }
    }

    init {
        val keysDir = File(keysPath)
        isEnabled = keysDir.exists() && keysDir.listFiles()?.isNotEmpty() == true

        summaryProvider = SummaryProvider<FirmwareImportPreference> { preference ->
            val defaultString = if (preference.isEnabled)
                context.getString(R.string.firmware_not_installed)
            else
                context.getString(R.string.firmware_keys_needed)

            getPersistedString(defaultString)
        }
    }

    override fun onClick() = documentPicker.launch(arrayOf("application/zip"))

    /**
     * Checks if the given directory stores a valid firmware. For that, all files must be NCAs and
     * one of them must store the firmware version.
     * @return A pair that tells if the firmware is valid, and if so, which firmware version it is
     */
    private fun isFirmwareValid(cacheFirmwareDir : File) : Firmware {
        val filterNCA = FilenameFilter { _, dirName -> dirName.endsWith(".nca") }

        val unfilteredNumOfFiles = cacheFirmwareDir.list()?.size ?: -1
        val filteredNumOfFiles = cacheFirmwareDir.list(filterNCA)?.size ?: -2

        return if (unfilteredNumOfFiles == filteredNumOfFiles) {
            val version = fetchFirmwareVersion(cacheFirmwareDir.path, keysPath)
            Firmware(version.isNotEmpty(), version)
        } else Firmware(false, "")
    }

    private external fun fetchFirmwareVersion(systemArchivesPath : String, keysPath : String) : String
    private external fun fetchFirmwareVersionRecord(systemArchivesPath : String, keysPath : String) : String
    private external fun extractFonts(systemArchivesPath : String, keysPath : String, fontsPath : String)
}
