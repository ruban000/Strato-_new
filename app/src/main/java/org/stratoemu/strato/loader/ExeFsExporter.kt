package org.stratoemu.strato.loader

internal object ExeFsExporter {
    external fun listFiles(format: Int, romFd: Int, keysPath: String): Array<String>?
    external fun extractFiles(format: Int, romFd: Int, keysPath: String, selectedNames: Array<String>, outputDirectory: String): Boolean
}
