package org.dicomnavxr.research;

import android.content.Context;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.List;
import java.util.regex.Pattern;

final class LocalPackageStore {
    private static final String PENDING_PREFIX = "pending-";
    private static final String GENERATION_PREFIX = "generation-";
    private static final String BALANCED_MESH = "balanced.ply";
    private static final String FASTEST_MESH = "fastest.ply";
    private static final Pattern ID = Pattern.compile("[0-9a-f]{32}");
    private static final Pattern STATE = Pattern.compile(
            "current=([0-9a-f]{32}|)\nprevious=([0-9a-f]{32}|)\nrequest=([0-9a-f]{32}|)\n"
                    + "result=(validating|active|invalid|upload_failed|storage_failed)\n");
    private static final int MAX_STATE_BYTES = 192;

    enum Origin {
        INCOMING(0), CURRENT(1), PREVIOUS(2);

        final int nativeValue;

        Origin(int nativeValue) {
            this.nativeValue = nativeValue;
        }
    }

    enum Kind {
        CT("ct-packages", ".lvrct"), MESH("mesh-packages", ".ply"),
        PAIR("paired-packages", ".pair");

        final String directory;
        final String suffix;

        Kind(String directory, String suffix) {
            this.directory = directory;
            this.suffix = suffix;
        }
    }

    record Selection(String id, Path path, Origin origin) {}

    record PairFiles(Path volume, Path mesh) {
        boolean available() {
            return isFile(volume) && isFile(mesh);
        }
    }

    static PairFiles pairFiles(Path directory, int profile) {
        return switch (profile) {
            case 0 -> new PairFiles(directory.resolve("volume.lvrct"), directory.resolve("mesh.ply"));
            case 1, 2 -> new PairFiles(directory.resolve("speed-" + profile + ".lvrct"),
                    directory.resolve("speed-" + profile + ".ply"));
            default -> throw new IllegalArgumentException("Invalid pair profile");
        };
    }

    static boolean hasSharedVolumeMeshes(Path directory) {
        return isFile(directory.resolve(BALANCED_MESH)) && isFile(directory.resolve(FASTEST_MESH));
    }

    static Path sharedVolumeMesh(Path directory, int profile) {
        return switch (profile) {
            case 0 -> pairFiles(directory, 0).mesh();
            case 1 -> directory.resolve(BALANCED_MESH);
            case 2 -> directory.resolve(FASTEST_MESH);
            default -> throw new IllegalArgumentException("Invalid mesh profile");
        };
    }

    private static List<PairFiles> allPairFiles(Path directory) {
        return List.of(pairFiles(directory, 0), pairFiles(directory, 1), pairFiles(directory, 2));
    }

    private record State(String current, String previous, String request, String result) {}

    private final Path directory;
    private final Path statePath;
    private final String suffix;
    private final Kind kind;

    LocalPackageStore(Context context, Kind kind) {
        this.kind = kind;
        directory = context.getNoBackupFilesDir().toPath().resolve(kind.directory);
        statePath = directory.resolve("state");
        suffix = kind.suffix;
    }

    Selection incoming() throws IOException {
        Files.createDirectories(directory);
        State state = readState();
        if (state.result.equals("validating")) {
            Path claimed = path(GENERATION_PREFIX, state.request);
            if (isPackage(claimed)) {
                return new Selection(state.request, claimed, Origin.INCOMING);
            }
            Path pending = path(PENDING_PREFIX, state.request);
            if (isPackage(pending)) {
                return claim(pending, state.request);
            }
            reject(state.request, "storage_failed");
            state = readState();
        }

        String id = null;
        try (var files = Files.newDirectoryStream(directory, PENDING_PREFIX + "*" + suffix)) {
            for (Path file : files) {
                String name = file.getFileName().toString();
                if (name.length() != PENDING_PREFIX.length() + 32 + suffix.length()) {
                    continue;
                }
                String candidate = name.substring(PENDING_PREFIX.length(), name.length() - suffix.length());
                if (ID.matcher(candidate).matches() && !candidate.equals(state.current)
                        && !candidate.equals(state.previous) && isPackage(file)
                        && (id == null || candidate.compareTo(id) < 0)) {
                    id = candidate;
                }
            }
        }
        if (id == null) {
            return null;
        }
        // Record the request first so a restart can resume on either side of the claim rename.
        writeState(new State(state.current, state.previous, id, "validating"));
        return claim(path(PENDING_PREFIX, id), id);
    }

    Selection committed(Origin origin) throws IOException {
        State state = readState();
        String id = origin == Origin.CURRENT ? state.current : state.previous;
        if (id.isEmpty()) {
            return null;
        }
        Path file = path(GENERATION_PREFIX, id);
        return isPackage(file) ? new Selection(id, file, origin) : null;
    }

    void activate(String id, int origin) throws IOException {
        State state = readState();
        if (origin == Origin.CURRENT.nativeValue && id.equals(state.current)) {
            return;
        }
        if (origin == Origin.PREVIOUS.nativeValue && id.equals(state.previous)) {
            writeState(new State(id, state.current, state.request, state.result));
            return;
        }
        if (origin != Origin.INCOMING.nativeValue || !id.equals(state.request)
                || !state.result.equals("validating")) {
            throw new IOException("Package request changed");
        }
        // The XR thread calls this after preparing the candidate's GPU resources.
        Path generation = path(GENERATION_PREFIX, id);
        if (kind == Kind.PAIR) {
            PairFiles baseline = pairFiles(generation, 0);
            sync(baseline.volume, false);
            sync(baseline.mesh, false);
            if (hasSharedVolumeMeshes(generation)) {
                sync(generation.resolve(BALANCED_MESH), false);
                sync(generation.resolve(FASTEST_MESH), false);
            }
            for (int profile = 1; profile <= 2; profile++) {
                PairFiles speed = pairFiles(generation, profile);
                if (speed.available()) {
                    sync(speed.volume, false);
                    sync(speed.mesh, false);
                }
            }
        }
        sync(generation, kind == Kind.PAIR);
        sync(directory, true);
        if (writeState(new State(id, state.current, id, "active")) && !state.previous.isEmpty()) {
            deleteGeneration(state.previous);
        }
    }

    void reject(String id, String result) throws IOException {
        State state = readState();
        if (id.equals(state.request) && state.result.equals("validating")) {
            if (writeState(new State(state.current, state.previous, id, result))) {
                deleteGeneration(id);
            }
        }
    }

    private Selection claim(Path pending, String id) throws IOException {
        Path claimed = path(GENERATION_PREFIX, id);
        try {
            rename(pending, claimed);
        } catch (IOException error) {
            reject(id, "storage_failed");
            throw error;
        }
        return new Selection(id, claimed, Origin.INCOMING);
    }

    private State readState() throws IOException {
        if (Files.notExists(statePath, LinkOption.NOFOLLOW_LINKS)) {
            return new State("", "", "", "");
        }
        if (!isFile(statePath)) {
            throw new IOException("Invalid package state");
        }
        try (var input = Files.newByteChannel(statePath, LinkOption.NOFOLLOW_LINKS)) {
            var data = ByteBuffer.allocate(MAX_STATE_BYTES + 1);
            while (data.hasRemaining() && input.read(data) != -1) {
                // This channel reads a regular file. Its position advances after each read.
            }
            var matcher = STATE.matcher(new String(data.array(), 0, data.position(), StandardCharsets.US_ASCII));
            if (!data.hasRemaining() || !matcher.matches() || matcher.group(3).isEmpty()
                    || (!matcher.group(1).isEmpty() && matcher.group(1).equals(matcher.group(2)))
                    || (matcher.group(4).equals("validating")
                        && (matcher.group(3).equals(matcher.group(1)) || matcher.group(3).equals(matcher.group(2))))) {
                throw new IOException("Invalid package state");
            }
            return new State(matcher.group(1), matcher.group(2), matcher.group(3), matcher.group(4));
        }
    }

    private boolean writeState(State state) throws IOException {
        Path temporary = Files.createTempFile(directory, "state-", ".tmp");
        boolean published = false;
        try {
            byte[] data = ("current=" + state.current + "\nprevious=" + state.previous
                    + "\nrequest=" + state.request + "\nresult=" + state.result + "\n")
                    .getBytes(StandardCharsets.US_ASCII);
            try (var output = new FileOutputStream(temporary.toFile())) {
                output.write(data);
                output.getFD().sync();
            }
            rename(temporary, statePath);
            published = true;
        } finally {
            if (!published) {
                Files.deleteIfExists(temporary);
            }
        }
        try {
            sync(directory, true);
            return true;
        } catch (IOException ignored) {
            // The new state is visible. Keep the superseded files if its directory sync fails.
            return false;
        }
    }

    private void deleteGeneration(String id) {
        try {
            Path generation = path(GENERATION_PREFIX, id);
            if (kind == Kind.PAIR && isPackage(generation)) {
                Files.deleteIfExists(generation.resolve(BALANCED_MESH));
                Files.deleteIfExists(generation.resolve(FASTEST_MESH));
                for (PairFiles files : allPairFiles(generation)) {
                    Files.deleteIfExists(files.volume);
                    Files.deleteIfExists(files.mesh);
                }
            }
            Files.deleteIfExists(generation);
        } catch (IOException ignored) {
            // The committed state already stopped referencing this file.
        }
    }

    private Path path(String prefix, String id) {
        return directory.resolve(prefix + id + suffix);
    }

    private static boolean isFile(Path file) {
        return Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS);
    }

    private boolean isPackage(Path path) {
        return kind == Kind.PAIR ? Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS) : isFile(path);
    }

    private static void rename(Path source, Path target) throws IOException {
        try {
            Os.rename(source.toString(), target.toString());
        } catch (ErrnoException error) {
            throw new IOException("Could not rename a package file", error);
        }
    }

    private static void sync(Path path, boolean requireDirectory) throws IOException {
        int flags = OsConstants.O_RDONLY
                | OsConstants.O_NOFOLLOW | (requireDirectory ? OsConstants.O_NONBLOCK : 0);
        try {
            FileDescriptor descriptor = Os.open(path.toString(), flags, 0);
            try {
                if (requireDirectory && !OsConstants.S_ISDIR(Os.fstat(descriptor).st_mode)) {
                    throw new IOException("Package storage is not a directory");
                }
                Os.fsync(descriptor);
            } finally {
                Os.close(descriptor);
            }
        } catch (ErrnoException error) {
            throw new IOException("Could not sync package storage", error);
        }
    }
}
