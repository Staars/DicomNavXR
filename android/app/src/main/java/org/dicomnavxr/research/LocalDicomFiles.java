package org.dicomnavxr.research;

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
import android.util.Log;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.IntConsumer;

final class LocalDicomFiles implements AutoCloseable {
    private static final String LOG_TAG = "DicomNavXR";
    private static final String STORAGE_PACKAGE = "com.android.externalstorage";
    private static final String STORAGE_AUTHORITY = "com.android.externalstorage.documents";
    private static final String STORAGE_PROVIDER = STORAGE_PACKAGE + ".ExternalStorageProvider";
    private static final int MAX_FILES = 4096;
    private static final int TRIAL_ROI_SLICES = 300;
    // Allow the 500 MiB benchmark's pixel data plus DICOM file metadata.
    private static final long MAX_BYTES = 768L * 1024 * 1024;
    private static final long MIB = 1024L * 1024;
    // Keep the 4x fixture's byte allowance while accommodating finer axial sampling.
    private static final int SYNTHETIC_HYBRID_MAX_FILES = 512;
    private static final int LOCAL_HYBRID_MAX_FILES = 1024;
    private static final long HYBRID_MAX_BYTES = 160 * MIB;
    private static final Map<Integer, Long> SYNTHETIC_HYBRID_LIMITS = Map.of(
            128, 32 * MIB, 256, 32 * MIB, SYNTHETIC_HYBRID_MAX_FILES, HYBRID_MAX_BYTES);
    private static final String SYNTHETIC_ENVELOPE = "# DicomNavXR synthetic envelope; DICOM LPS mm";
    private static final String LEGACY_SYNTHETIC_ENVELOPE = "# LiverNavXR synthetic envelope; DICOM LPS mm";
    private static final long MAX_ENVELOPE_BYTES = 2L * 1024 * 1024;

    private final Path directory;
    private final String[] paths;

    private LocalDicomFiles(Path directory, int fileCount) throws IOException {
        paths = new String[fileCount];
        this.directory = Files.createDirectory(directory);
    }

    static Path stagingDirectory(Context context) {
        return context.getCacheDir().toPath().resolve("dicom-import");
    }

    static String[] trialRoiPaths(Context context, CancellationSignal cancellation,
                                  IntConsumer reportProgress) throws IOException {
        Path directory = context.getNoBackupFilesDir().toPath().resolve("ct-trial-roi");
        return stagedSlicePaths(directory, TRIAL_ROI_SLICES, TRIAL_ROI_SLICES, MAX_BYTES, Map.of(),
                R.string.dicom_trial_roi_unreadable, cancellation, reportProgress);
    }

    record HybridPaths(String[] dicom, String envelope) {}

    static HybridPaths trialHybridPaths(Context context, CancellationSignal cancellation,
                                       IntConsumer reportProgress) throws IOException {
        int error = R.string.dicom_trial_hybrid_unreadable;
        Path directory = context.getNoBackupFilesDir().toPath().resolve("ct-hybrid");
        Path envelope = directory.resolve("envelope.obj");
        if (!Files.isDirectory(directory, LinkOption.NOFOLLOW_LINKS)
                || !Files.isRegularFile(envelope, LinkOption.NOFOLLOW_LINKS)
                || Files.size(envelope) <= 0 || Files.size(envelope) > MAX_ENVELOPE_BYTES) {
            throw new ImportProblem(error);
        }
        boolean synthetic;
        try (var reader = Files.newBufferedReader(envelope)) {
            String header = reader.readLine();
            synthetic = SYNTHETIC_ENVELOPE.equals(header) || LEGACY_SYNTHETIC_ENVELOPE.equals(header);
        }
        int maxFiles = synthetic ? SYNTHETIC_HYBRID_MAX_FILES : LOCAL_HYBRID_MAX_FILES;
        String[] dicom = stagedSlicePaths(directory.resolve("dicom"), 2, maxFiles,
                HYBRID_MAX_BYTES, synthetic ? SYNTHETIC_HYBRID_LIMITS : Map.of(),
                error, cancellation, reportProgress);
        return new HybridPaths(dicom, envelope.toString());
    }

    private static String[] stagedSlicePaths(Path directory, int minCount, int maxCount, long maxBytes,
                                             Map<Integer, Long> byteLimitByCount,
                                             int readError, CancellationSignal cancellation,
                                             IntConsumer reportProgress)
            throws IOException {
        if (!Files.isDirectory(directory, LinkOption.NOFOLLOW_LINKS)) {
            throw new ImportProblem(readError);
        }
        long remaining = maxBytes;
        List<String> paths = new ArrayList<>(maxCount);
        try (DirectoryStream<Path> children = Files.newDirectoryStream(directory)) {
            for (Path child : children) {
                cancellation.throwIfCanceled();
                BasicFileAttributes attributes = Files.readAttributes(child, BasicFileAttributes.class,
                        LinkOption.NOFOLLOW_LINKS);
                if (paths.size() == maxCount || !attributes.isRegularFile()
                        || !child.getFileName().toString().matches("slice-[0-9]+\\.dcm")
                        || attributes.size() <= 0 || attributes.size() > remaining) {
                    throw new ImportProblem(readError);
                }
                remaining -= attributes.size();
                paths.add(child.toString());
                reportProgress.accept(Math.min(99, 100 * paths.size() / maxCount));
            }
        } catch (DirectoryIteratorException error) {
            throw error.getCause();
        }
        if (paths.size() < minCount || (!byteLimitByCount.isEmpty()
                && maxBytes - remaining > byteLimitByCount.getOrDefault(paths.size(), 0L))) {
            throw new ImportProblem(readError);
        }
        reportProgress.accept(100);
        Log.i(LOG_TAG, "DICOM trial staged");
        return paths.toArray(new String[0]);
    }

    static LocalDicomFiles stage(Context context, Uri tree, CancellationSignal cancellation,
                                 IntConsumer reportProgress)
            throws IOException {
        String treeId = verifiedTreeId(context.getPackageManager(), tree);
        ContentResolver resolver = context.getContentResolver();
        List<Uri> children = directFiles(resolver, tree, treeId, cancellation);
        Log.i(LOG_TAG, "DICOM stage started");
        Path directory = stagingDirectory(context);
        clearStage(directory);
        LocalDicomFiles staged = new LocalDicomFiles(directory, children.size());
        try {
            byte[] buffer = new byte[64 * 1024];
            long remaining = MAX_BYTES;
            int progress = 0;
            reportProgress.accept(progress);
            for (int index = 0; index < children.size(); ++index) {
                cancellation.throwIfCanceled();
                Path target = directory.resolve(index + ".dcm");
                remaining = copy(resolver, children.get(index), target, buffer, remaining,
                        cancellation);
                staged.paths[index] = target.toString();
                int completed = 100 * (index + 1) / children.size();
                if (completed != progress) {
                    progress = completed;
                    reportProgress.accept(progress);
                }
            }
            Log.i(LOG_TAG, "DICOM stage complete");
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
