/*
 * SPDX-License-Identifier: MPL-2.0
 * Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)
 */

package org.stratoemu.strato

import android.content.ComponentName
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.drawable.Icon
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ScrollView
import androidx.activity.result.contract.ActivityResultContracts
import com.google.android.material.button.MaterialButton
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.stratoemu.strato.loader.ExeFsExporter
import android.os.Bundle
import android.view.KeyEvent
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.activity.result.ActivityResultLauncher
import androidx.appcompat.app.AlertDialog
import com.google.android.material.bottomsheet.BottomSheetBehavior
import com.google.android.material.bottomsheet.BottomSheetDialogFragment
import com.google.android.material.snackbar.Snackbar
import org.stratoemu.strato.data.AppItem
import org.stratoemu.strato.data.AppItemTag
import org.stratoemu.strato.databinding.AppDialogBinding
import org.stratoemu.strato.loader.LoaderResult
import org.stratoemu.strato.settings.SettingsActivity
import org.stratoemu.strato.utils.SaveManagementUtils
import org.stratoemu.strato.utils.serializable

/**
 * This dialog is used to show extra game metadata and provide extra options such as pinning the game to the home screen
 */
class AppDialog : BottomSheetDialogFragment() {
    companion object {
        /**
         * @param item This is used to hold the [AppItem] between instances
         */
        fun newInstance(item : AppItem) : AppDialog {
            val args = Bundle()
            args.putSerializable(AppItemTag, item)

            val fragment = AppDialog()
            fragment.arguments = args
            return fragment
        }
    }

    private lateinit var binding : AppDialogBinding

    private val item by lazy { requireArguments().serializable<AppItem>(AppItemTag)!! }

    /**
     * Used to manage save files
     */
    private lateinit var documentPicker : ActivityResultLauncher<Array<String>>
    private lateinit var startForResultExportSave : ActivityResultLauncher<Intent>
    private lateinit var createExeFsDocument : ActivityResultLauncher<String>
    private var pendingExeFsZip : File? = null

    override fun onCreate(savedInstanceState : Bundle?) {
        super.onCreate(savedInstanceState)
        documentPicker = SaveManagementUtils.registerDocumentPicker(requireActivity()) {
            val isSaveFileOfThisGame = SaveManagementUtils.saveFolderGameExists(item.titleId)
            binding.deleteSave.isEnabled = isSaveFileOfThisGame
            binding.exportSave.isEnabled = isSaveFileOfThisGame
        }
        startForResultExportSave = SaveManagementUtils.registerStartForResultExportSave(requireActivity())
        createExeFsDocument = registerForActivityResult(ActivityResultContracts.CreateDocument("application/zip")) { uri ->
            val zip = pendingExeFsZip
            pendingExeFsZip = null
            if (uri != null && zip != null) {
                Thread {
                    try {
                        requireContext().contentResolver.openOutputStream(uri)?.use { output -> zip.inputStream().use { input -> input.copyTo(output) } }
                            ?: throw IllegalStateException("Could not open destination")
                        zip.delete()
                        requireActivity().runOnUiThread { Snackbar.make(binding.root, "ExeFS ZIP exported", Snackbar.LENGTH_LONG).show() }
                    } catch (e: Exception) {
                        requireActivity().runOnUiThread { Snackbar.make(binding.root, "ExeFS export failed: " + e.message, Snackbar.LENGTH_LONG).show() }
                    }
                }.start()
            } else zip?.delete()
        }
    }

    /**
     * This inflates the layout of the dialog after initial view creation
     */
    override fun onCreateView(inflater : LayoutInflater, container : ViewGroup?, savedInstanceState : Bundle?) = AppDialogBinding.inflate(inflater).also { binding = it }.root

    override fun onViewCreated(view : View, savedInstanceState : Bundle?) {
        super.onViewCreated(view, savedInstanceState)

        // Set the peek height after the root view has been laid out
        view.apply {
            post {
                val behavior = BottomSheetBehavior.from(parent as View)
                behavior.peekHeight = height
            }
        }

        binding.gameIcon.setImageBitmap(item.bitmapIcon)
        binding.gameTitle.text = item.title
        binding.gameVersion.text = item.version ?: item.loaderResultString(requireContext())
        binding.gameTitleId.text = item.titleId
        binding.gameAuthor.text = item.author

        binding.gamePlay.isEnabled = item.loaderResult == LoaderResult.Success
        binding.gamePlay.setOnClickListener {
            startActivity(Intent(activity, EmulationActivity::class.java).apply {
                putExtras(requireArguments())
            })
        }

        binding.gameSettings.isEnabled = item.loaderResult == LoaderResult.Success
        binding.gameSettings.setOnClickListener {
            startActivity(Intent(activity, SettingsActivity::class.java).apply {
                putExtras(requireArguments())
            })
        }

        val shortcutManager = requireActivity().getSystemService(ShortcutManager::class.java)
        binding.gamePin.isEnabled = shortcutManager.isRequestPinShortcutSupported

        binding.gamePin.setOnClickListener {
            val info = ShortcutInfo.Builder(context, item.title)
            info.setShortLabel(item.title)
            info.setActivity(ComponentName(requireContext(), EmulationActivity::class.java))
            info.setIcon(Icon.createWithAdaptiveBitmap(item.bitmapIcon))

            val intent = Intent(context, EmulationActivity::class.java)
            intent.data = item.uri
            intent.action = Intent.ACTION_VIEW

            info.setIntent(intent)

            shortcutManager.requestPinShortcut(info.build(), null)
        }

        val saveExists = SaveManagementUtils.saveFolderGameExists(item.titleId)

        binding.deleteSave.isEnabled = saveExists
        binding.deleteSave.setOnClickListener {
            AlertDialog.Builder(requireContext())
                .setTitle(getString(R.string.delete_save_confirmation_message))
                .setMessage(getString(R.string.action_irreversible))
                .setNegativeButton(getString(R.string.no), null)
                .setPositiveButton(getString(R.string.yes)) { _, _ ->
                    SaveManagementUtils.deleteSaveFile(item.titleId)
                    binding.deleteSave.isEnabled = false
                    binding.exportSave.isEnabled = false
                }.show()
        }

        binding.importSave.setOnClickListener {
            SaveManagementUtils.importSave(documentPicker)
        }

        val exportExeFsButton = MaterialButton(requireContext()).apply {
            text = "Export ExeFS"
            isEnabled = item.loaderResult == LoaderResult.Success && (item.format.name == "NSP" || item.format.name == "XCI")
        }
        binding.flexboxSaves.addView(exportExeFsButton, 0)
        exportExeFsButton.setOnClickListener {
            exportExeFsButton.isEnabled = false
            Thread {
                try {
                    val keysPath = requireContext().filesDir.canonicalPath + "/keys/"
                    val names = requireContext().contentResolver.openFileDescriptor(item.uri, "r")!!.use { descriptor ->
                        ExeFsExporter.listFiles(item.format.format, descriptor.fd, keysPath)
                    }
                    requireActivity().runOnUiThread {
                        exportExeFsButton.isEnabled = true
                        if (names.isNullOrEmpty()) Snackbar.make(binding.root, "No ExeFS files found. Check the game file and keys.", Snackbar.LENGTH_LONG).show()
                        else showExeFsSelection(names, keysPath, exportExeFsButton)
                    }
                } catch (e: Exception) {
                    requireActivity().runOnUiThread {
                        exportExeFsButton.isEnabled = true
                        Snackbar.make(binding.root, "Could not read ExeFS: " + e.message, Snackbar.LENGTH_LONG).show()
                    }
                }
            }.start()
        }

        binding.exportSave.isEnabled = saveExists
        binding.exportSave.setOnClickListener {
            SaveManagementUtils.exportSave(requireContext(), startForResultExportSave, item.titleId, "${item.title} (v${binding.gameVersion.text}) [${item.titleId}]")
        }

        binding.gameTitleId.setOnLongClickListener {
            val clipboard = requireActivity().getSystemService(android.content.Context.CLIPBOARD_SERVICE) as android.content.ClipboardManager
            clipboard.setPrimaryClip(android.content.ClipData.newPlainText("Title ID", item.titleId))
            Snackbar.make(binding.root, getString(R.string.copied_to_clipboard), Snackbar.LENGTH_SHORT).show()
            true
        }

        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_BUTTON_B && event.action == KeyEvent.ACTION_UP) {
                dialog?.onBackPressed()
                true
            } else {
                false
            }
        }
    }
    private fun showExeFsSelection(names: Array<String>, keysPath: String, exportButton: MaterialButton) {
        val context = requireContext()
        val container = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL; setPadding(24, 8, 24, 0) }
        val actions = LinearLayout(context).apply { orientation = LinearLayout.HORIZONTAL }
        val selectAll = Button(context).apply { text = "Select all" }
        val deselectAll = Button(context).apply { text = "Deselect all" }
        actions.addView(selectAll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        actions.addView(deselectAll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        container.addView(actions)
        val list = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL }
        val checks = names.map { name -> CheckBox(context).apply { text = name; isChecked = true }.also { list.addView(it) } }
        container.addView(ScrollView(context).apply { addView(list) }, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 420))
        selectAll.setOnClickListener { checks.forEach { it.isChecked = true } }
        deselectAll.setOnClickListener { checks.forEach { it.isChecked = false } }
        val dialog = AlertDialog.Builder(context).setTitle("Choose ExeFS files").setView(container).setNegativeButton("Cancel", null).setPositiveButton("Export", null).create()
        dialog.setOnShowListener {
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                val selected = names.filterIndexed { index, _ -> checks[index].isChecked }
                if (selected.isEmpty()) { Snackbar.make(binding.root, "Select at least one file", Snackbar.LENGTH_SHORT).show(); return@setOnClickListener }
                dialog.dismiss()
                exportButton.isEnabled = false
                Thread {
                    var extractedDir: File? = null
                    try {
                        extractedDir = File(requireContext().cacheDir, "exefs_export_" + System.currentTimeMillis())
                        val extracted = requireContext().contentResolver.openFileDescriptor(item.uri, "r")!!.use { descriptor ->
                            ExeFsExporter.extractFiles(item.format.format, descriptor.fd, keysPath, selected.toTypedArray(), extractedDir!!.absolutePath)
                        }
                        if (!extracted) throw IllegalStateException("Native extraction failed")
                        val zip = File(requireContext().cacheDir, item.title.replace(Regex("[^A-Za-z0-9._-]"), "_") + "_ExeFS.zip")
                        ZipOutputStream(zip.outputStream().buffered()).use { output ->
                            selected.forEach { name ->
                                val source = File(extractedDir!!, name)
                                output.putNextEntry(ZipEntry(name))
                                source.inputStream().buffered().use { it.copyTo(output) }
                                output.closeEntry()
                            }
                        }
                        extractedDir!!.deleteRecursively()
                        requireActivity().runOnUiThread { exportButton.isEnabled = true; pendingExeFsZip = zip; createExeFsDocument.launch(zip.name) }
                    } catch (e: Exception) {
                        extractedDir?.deleteRecursively()
                        requireActivity().runOnUiThread { exportButton.isEnabled = true; Snackbar.make(binding.root, "ExeFS export failed: " + e.message, Snackbar.LENGTH_LONG).show() }
                    }
                }.start()
            }
        }
        dialog.show()
    }

}
