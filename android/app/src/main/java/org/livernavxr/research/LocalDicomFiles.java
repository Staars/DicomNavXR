package org.livernavxr.research;

import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

final class LocalDicomFiles implements AutoCloseable {
    private static final String STORAGE_PACKAGE = "com.android.externalstorage";
    private static final String STORAGE_AUTHORITY = "com.android.externalstorage.documents";
    private static final String STORAGE_PROVIDER = STORAGE_PACKAGE + ".ExternalStorageProvider";
    private static final int MAX_FILES = 4096;
    // Allow the 500 MiB benchmark's pixel data plus DICOM file metadata.
    private static final long MAX_BYTES = 768L * 1024 * 1024;

    private final Path directory;
    private final String[] paths;

    private LocalDicomFiles(Path directory, int fileCount) throws IOException {
        paths = new String[fileCount];
        this.directory = Files.createDirectory(directory);
    }

    static Path stagingDirectory(Context context) {
        return context.getCacheDir().toPath().resolve("dicom-import");
    }

    static LocalDicomFiles stage(Context context, Uri tree, CancellationSignal cancellation)
            throws IOException {
        String treeId = verifiedTreeId(context.getPackageManager(), tree);
        ContentResolver resolver = context.getContentResolver();
        List<Uri> children = directFiles(resolver, tree, treeId, cancellation);
        Path directory = stagingDirectory(context);
        clearStage(directory);
        LocalDicomFiles staged = new LocalDicomFiles(directory, children.size());
        try {
            byte[] buffer = new byte[64 * 1024];
            long remaining = MAX_BYTES;
            for (int index = 0; index < children.size(); ++index) {
                cancellation.throwIfCanceled();
                Path target = directory.resolve(index + ".dcm");
                remaining = copy(resolver, children.get(index), target, buffer, remaining,
                        cancellation);
                staged.paths[index] = target.toString();
            }
            return staged;
        } catch (IOException | RuntimeException error) {
            try {
                staged.close();
            } catch (IOException | SecurityException cleanupError) {
                error.addSuppressed(cleanupError);
            }
            throw error;
        }
    }

    private static String verifiedTreeId(PackageManager manager, Uri tree) throws ImportProblem {
        // EXTRA_LOCAL_ONLY is a picker hint. Check the selected provider independently.
        if (tree == null || !ContentResolver.SCHEME_CONTENT.equals(tree.getScheme())
                || !STORAGE_AUTHORITY.equals(tree.getEncodedAuthority())
                || !DocumentsContract.isTreeUri(tree)) {
            throw new ImportProblem(R.string.dicom_unverified_source);
        }
        ProviderInfo provider = manager.resolveContentProvider(STORAGE_AUTHORITY,
                PackageManager.MATCH_SYSTEM_ONLY);
        if (provider == null || !STORAGE_PACKAGE.equals(provider.packageName)
                || !STORAGE_PROVIDER.equals(provider.name)) {
            throw new ImportProblem(R.string.dicom_unverified_source);
        }
        String treeId = DocumentsContract.getTreeDocumentId(tree);
        if ((!treeId.startsWith("primary:") && !treeId.startsWith("home:"))
                || !DocumentsContract.buildTreeDocumentUri(STORAGE_AUTHORITY, treeId).equals(tree)) {
            throw new ImportProblem(R.string.dicom_unverified_source);
        }
        return treeId;
    }

    private static List<Uri> directFiles(ContentResolver resolver, Uri tree, String treeId,
                                         CancellationSignal cancellation) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, treeId);
        String[] projection = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_MIME_TYPE,
                Document.COLUMN_FLAGS};
        List<Uri> files = new ArrayList<>();
        try (Cursor rows = resolver.query(children, projection, null, null, null, cancellation)) {
            if (rows == null || rows.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING)) {
                throw new ImportProblem(R.string.dicom_folder_unreadable);
            }
            int idColumn = rows.getColumnIndexOrThrow(Document.COLUMN_DOCUMENT_ID);
            int mimeColumn = rows.getColumnIndexOrThrow(Document.COLUMN_MIME_TYPE);
            int flagsColumn = rows.getColumnIndexOrThrow(Document.COLUMN_FLAGS);
            while (rows.moveToNext()) {
                cancellation.throwIfCanceled();
                if (Document.MIME_TYPE_DIR.equals(rows.getString(mimeColumn))) {
                    continue;
                }
                if (files.size() == MAX_FILES) {
                    throw new ImportProblem(R.string.dicom_staging_limit);
                }
                String id = rows.getString(idColumn);
                if (id == null || (rows.getInt(flagsColumn) & Document.FLAG_VIRTUAL_DOCUMENT) != 0) {
                    throw new ImportProblem(R.string.dicom_unverified_source);
                }
                files.add(DocumentsContract.buildDocumentUriUsingTree(tree, id));
            }
        }
        if (files.size() < 2) {
            throw new ImportProblem(R.string.dicom_too_few_files);
        }
        return files;
    }

    private static long copy(ContentResolver resolver, Uri source, Path target, byte[] buffer,
                             long remaining, CancellationSignal cancellation) throws IOException {
        ParcelFileDescriptor descriptor = resolver.openFileDescriptor(source, "r", cancellation);
        if (descriptor == null) {
            throw new ImportProblem(R.string.dicom_folder_unreadable);
        }
        try (InputStream input = new ParcelFileDescriptor.AutoCloseInputStream(descriptor);
             OutputStream output = Files.newOutputStream(target)) {
            int read;
            while ((read = input.read(buffer)) != -1) {
                cancellation.throwIfCanceled();
                if (read > remaining) {
                    throw new ImportProblem(R.string.dicom_staging_limit);
                }
                output.write(buffer, 0, read);
                remaining -= read;
            }
        }
        return remaining;
    }

    String[] paths() {
        return paths;
    }

    static void clearStage(Path directory) throws IOException {
        if (Files.notExists(directory)) {
            return;
        }
        try (DirectoryStream<Path> files = Files.newDirectoryStream(directory)) {
            for (Path file : files) {
                Files.deleteIfExists(file);
            }
        } catch (DirectoryIteratorException error) {
            throw error.getCause();
        }
        Files.deleteIfExists(directory);
    }

    @Override
    public void close() throws ImportProblem {
        try {
            clearStage(directory);
        } catch (IOException | SecurityException error) {
            throw new ImportProblem(R.string.dicom_staging_cleanup_failed);
        }
    }

    static final class ImportProblem extends IOException {
        private static final long serialVersionUID = 1L;

        final int messageId;

        ImportProblem(int messageId) {
            this.messageId = messageId;
        }
    }
}
