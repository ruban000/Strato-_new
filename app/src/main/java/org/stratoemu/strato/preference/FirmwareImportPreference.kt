/*
 * SPDX-License-Identifier: MPL-2.0
 * Copyright © 2023 Strato Team and Contributors (https://github.com/strato-emu/)
 */

package org.stratoemu.strato.preference

import android.content.Context
import android.content.ClipData
import android.content.ClipboardManager
import android.util.AttributeSet
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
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
import java.io.IOException

class FirmwareImportPreference @JvmOverloads constructor(context : Context, attrs : AttributeSet? = null, defStyleAttr : Int = androidx.preference.R.attr.preferenceStyle) : Preference(context, attrs, defStyleAttr) {
    private class Firmware(val valid : Boolean, val version : String, val ncaDirectory : File?, val reason : String = "")

    private val firmwarePath = File(context.getPublicFilesDir().canonicalPath + "/switch/nand/system/Contents/registered/")
    private val keysPath = "${context.filesDir.canonicalPath}/keys/"
    private val fontsPath = "${context.getPublicFilesDir().canonicalPath}/fonts/"

    private val documentPicker = (context as ComponentActivity).registerForActivityResult(ActivityResultContracts.OpenDocument()) {
        it?.let { uri ->
            val cacheFirmwareDir = File("${context.cacheDir.path}/registered/")

            val task : () -> Unit = {
                var messageToShow = R.string.error
                var diagnosticMessage : String? = null

                try {
                    // Start clean: a previous interrupted import must not contaminate this archive.
                    cacheFirmwareDir.deleteRecursively()
                    if (!cacheFirmwareDir.mkdirs()) {
                        throw IOException("Unable to create firmware extraction directory")
                    }

                    val inputZip = context.contentResolver.openInputStream(uri)
                        ?: throw IOException("Unable to open selected firmware archive")
                    inputZip.use { ZipUtils.unzip(it, cacheFirmwareDir) }

                    val firmware = isFirmwareValid(cacheFirmwareDir)
                    if (!firmware.valid || firmware.ncaDirectory == null) {
                        Log.w("FirmwareImport", "Rejected firmware archive: ${firmware.reason}")
                        diagnosticMessage = firmware.reason.ifBlank { "No readable firmware SystemVersion NCA was found." }
                        messageToShow = R.string.import_firmware_invalid_contents
                    } else {
                        // Stage a flat registered directory containing only the actual NCAs.
                        // Firmware ZIPs commonly wrap these files in a registered/ subdirectory.
                        val newFirmwareDir = File("${context.cacheDir.path}/registered-install/")
                        newFirmwareDir.deleteRecursively()
                        if (!newFirmwareDir.mkdirs()) {
                            throw IOException("Unable to create firmware staging directory")
                        }
                        val ncaFiles = firmware.ncaDirectory.listFiles()
                            ?.filter { it.isFile && it.extension.equals("nca", ignoreCase = true) }
                            ?: emptyList()
                        if (ncaFiles.isEmpty()) {
                            throw IOException("Validated firmware directory contains no NCA files")
                        }
                        ncaFiles.forEach { source ->
                            source.copyTo(File(newFirmwareDir, source.name), overwrite = true)
                        }

                        if (!firmwarePath.exists() && !firmwarePath.mkdirs()) {
                            throw IOException("Unable to create firmware installation directory")
                        }
                        newFirmwareDir.copyRecursively(firmwarePath, true)
                        newFirmwareDir.deleteRecursively()

                        persistString(firmware.version)
                        try {
                            val firmwareRecord = fetchFirmwareVersionRecord(firmware.ncaDirectory.path, keysPath)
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
                        CoroutineScope(Dispatchers.Main).launch { notifyChanged() }
                        messageToShow = R.string.import_firmware_success
                    }
                } catch (e : Exception) {
                    Log.e("FirmwareImport", "Firmware installation failed", e)
                    messageToShow = R.string.error
                } finally {
                    cacheFirmwareDir.deleteRecursively()
                    File("${context.cacheDir.path}/registered-install/").deleteRecursively()
                }

                Handler(Looper.getMainLooper()).post {
                    val activity = context as SettingsActivity
                    val displayMessage = diagnosticMessage ?: context.getString(messageToShow)
                    if (diagnosticMessage != null) {
                        AlertDialog.Builder(activity)
                            .setTitle("Firmware import failed")
                            .setMessage(displayMessage)
                            .setPositiveButton("Copy") { _, _ ->
                                val clipboard = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                clipboard.setPrimaryClip(ClipData.newPlainText("Firmware import diagnostic", displayMessage))
                                Toast.makeText(context, "Diagnostic copied", Toast.LENGTH_SHORT).show()
                            }
                            .setNegativeButton("Close", null)
                            .show()
                    } else {
                        Snackbar.make(activity.binding.root, displayMessage, Snackbar.LENGTH_LONG).show()
                    }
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
     * Find a directory containing firmware NCAs. This accepts both archives with NCAs at the
     * extraction root and archives wrapped in one or more folders (for example registered/).
     */
    private fun findNcaDirectory(directory : File) : File? {
        val children = directory.listFiles() ?: return null
        val files = children.filter { it.isFile }
        val ncaFiles = files.filter { it.extension.equals("nca", ignoreCase = true) }

        // Do not accept a candidate that mixes NCAs with unrelated files.
        val candidate = if (ncaFiles.isNotEmpty() && ncaFiles.size == files.size) directory else null
        val nested = children.filter { it.isDirectory }
            .mapNotNull { findNcaDirectory(it) }
            .maxByOrNull { it.listFiles()?.count { file -> file.isFile && file.extension.equals("nca", ignoreCase = true) } ?: 0 }

        val candidateCount = candidate?.listFiles()?.count { it.isFile && it.extension.equals("nca", ignoreCase = true) } ?: 0
        val nestedCount = nested?.listFiles()?.count { it.isFile && it.extension.equals("nca", ignoreCase = true) } ?: 0
        return if (candidateCount >= nestedCount) candidate else nested
    }

    private fun isFirmwareValid(cacheFirmwareDir : File) : Firmware {
        val ncaDirectory = findNcaDirectory(cacheFirmwareDir)
            ?: return Firmware(false, "", null, "No directory containing firmware .nca files was found in the selected ZIP. Check that this is the extracted firmware ZIP, not a nested archive.")
        val version = fetchFirmwareVersion(ncaDirectory.path, keysPath)
        if (version.startsWith("ERROR:"))
            return Firmware(false, "", ncaDirectory, version.removePrefix("ERROR:").trim())
        if (version.isBlank())
            return Firmware(false, "", ncaDirectory, "Firmware NCAs were found, but no readable SystemVersion NCA was detected. The archive may be incomplete, encrypted with unavailable keys, or use an unsupported layout.")
        return Firmware(true, version, ncaDirectory)
    }

    private external fun fetchFirmwareVersion(systemArchivesPath : String, keysPath : String) : String
    private external fun fetchFirmwareVersionRecord(systemArchivesPath : String, keysPath : String) : String
    private external fun extractFonts(systemArchivesPath : String, keysPath : String, fontsPath : String)
}
