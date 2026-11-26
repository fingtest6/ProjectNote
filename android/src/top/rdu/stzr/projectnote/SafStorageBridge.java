package top.rdu.stzr.projectnote;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

final class SafStorageBridge {
    static final int REQ_CODE_PICK_STORAGE_TREE = 9042;
    private static final long MAX_HISTORY_SYNC_BYTES = 512L * 1024L;

    private static final ExecutorService sExecutor = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "ProjectNoteSafMirror");
        t.setDaemon(true);
        return t;
    });

    private static final Map<String, String> sDirDocCache = new ConcurrentHashMap<>();
    private static volatile String sCachedTreeUri = "";

    private static final class SafNode {
        final String relPath;
        final String docId;
        final boolean isDir;
        final long lastModified;
        final long size;

        SafNode(String relPath, String docId, boolean isDir, long lastModified, long size) {
            this.relPath = relPath;
            this.docId = docId;
            this.isDir = isDir;
            this.lastModified = lastModified;
            this.size = size;
        }
    }

    private SafStorageBridge() {}

    static void clearCache() {
        sDirDocCache.clear();
        sCachedTreeUri = "";
    }

    private static void ensureCacheTree(String treeUriStr) {
        if (!treeUriStr.equals(sCachedTreeUri)) {
            sDirDocCache.clear();
            sCachedTreeUri = treeUriStr;
        }
    }

    static void pickStorageFolder(Context ctx) {
        if (!(ctx instanceof Activity)) {
            ProjectNoteActivity.notifySafFolderPicked(false, "", "__NO_ACTIVITY__");
            return;
        }
        final Activity act = (Activity) ctx;
        act.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    try {
                        Uri initialUri = DocumentsContract.buildDocumentUri(
                                "com.android.externalstorage.documents", "primary:Documents");
                        intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, initialUri);
                    } catch (Throwable ignored) {
                    }
                }
                act.startActivityForResult(intent, REQ_CODE_PICK_STORAGE_TREE);
            } catch (ActivityNotFoundException e) {
                ProjectNoteActivity.notifySafFolderPicked(false, "", "__NO_PICKER__");
            } catch (Throwable t) {
                ProjectNoteActivity.notifySafFolderPicked(false, "", "");
            }
        });
    }

    static void handleActivityResult(Context ctx, int resultCode, Intent data) {
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            ProjectNoteActivity.notifySafFolderPicked(false, "", "");
            return;
        }
        final Uri treeUri = data.getData();
        int takeFlags = data.getFlags() & (Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        if (takeFlags == 0) {
            takeFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
        }
        try {
            ctx.getContentResolver().takePersistableUriPermission(treeUri, takeFlags);
        } catch (SecurityException ignored) {
        }
        clearCache();
        final String displayPath = formatSafTreeDisplayName(ctx, treeUri);
        ProjectNoteActivity.notifySafFolderPicked(true, treeUri.toString(), displayPath);
    }

    static String formatSafTreeDisplayName(Context ctx, Uri treeUri) {
        if (treeUri == null) {
            return "";
        }
        try {
            final String docId = DocumentsContract.getTreeDocumentId(treeUri);
            if (docId != null && !docId.isEmpty()) {
                final int colon = docId.indexOf(':');
                if (colon >= 0) {
                    final String vol = docId.substring(0, colon);
                    final String sub = docId.substring(colon + 1);
                    if ("primary".equalsIgnoreCase(vol)) {
                        return sub.isEmpty() ? "内部存储根目录" : ("内部存储/" + sub);
                    }
                    if ("home".equalsIgnoreCase(vol)) {
                        return sub.isEmpty() ? "内部存储/Documents" : ("内部存储/Documents/" + sub);
                    }
                    return sub.isEmpty() ? ("外部存储 (" + vol + ")") : ("外部存储 (" + vol + ")/" + sub);
                }
                return docId;
            }
        } catch (Throwable ignored) {
        }
        try {
            final String treeId = DocumentsContract.getTreeDocumentId(treeUri);
            final Uri rootDoc = DocumentsContract.buildDocumentUriUsingTree(treeUri, treeId);
            final String name = queryDisplayName(ctx.getContentResolver(), rootDoc);
            if (name != null && !name.isEmpty()) {
                return name;
            }
        } catch (Throwable ignored) {
        }
        return treeUri.toString();
    }

    static boolean hasPersistedTreePermission(Context ctx, String treeUriStr) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty()) {
            return false;
        }
        try {
            final Uri target = Uri.parse(treeUriStr);
            final ContentResolver cr = ctx.getContentResolver();
            final List<UriPermission> perms = cr.getPersistedUriPermissions();
            boolean granted = false;
            for (UriPermission p : perms) {
                if (target.equals(p.getUri()) && p.isReadPermission() && p.isWritePermission()) {
                    granted = true;
                    break;
                }
            }
            if (!granted) {
                return false;
            }
            final String rootDocId = DocumentsContract.getTreeDocumentId(target);
            final Uri rootDocUri = DocumentsContract.buildDocumentUriUsingTree(target, rootDocId);
            try (Cursor c = cr.query(rootDocUri,
                    new String[]{DocumentsContract.Document.COLUMN_DOCUMENT_ID},
                    null, null, null)) {
                return c != null && c.moveToFirst();
            }
        } catch (Throwable t) {
            return false;
        }
    }

    static void queuePutFile(Context ctx, String treeUriStr, String localRootStr, String relPath) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty() || relPath == null || relPath.isEmpty()) {
            return;
        }
        final Context appCtx = ctx.getApplicationContext();
        final String cleanRel = normalizeRelPath(relPath);
        if (cleanRel.isEmpty()) {
            return;
        }
        sExecutor.execute(() -> {
            try {
                final File localFile = new File(localRootStr, cleanRel);
                if (!localFile.isFile()) {
                    return;
                }
                final Uri treeUri = Uri.parse(treeUriStr);
                final ContentResolver cr = appCtx.getContentResolver();
                ensureCacheTree(treeUriStr);
                final long safMod = putLocalFileToSaf(cr, treeUri, cleanRel, localFile);
                if (safMod > 0) {
                    Map<String, Long> manifest = loadManifest(localRootStr, treeUriStr);
                    manifest.put(cleanRel, safMod);
                    saveManifest(localRootStr, treeUriStr, manifest);
                }
            } catch (Throwable ignored) {
            }
        });
    }

    static void queueEnsureDir(Context ctx, String treeUriStr, String relDir) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty() || relDir == null || relDir.isEmpty()) {
            return;
        }
        final Context appCtx = ctx.getApplicationContext();
        final String cleanRel = normalizeRelPath(relDir);
        if (cleanRel.isEmpty()) {
            return;
        }
        sExecutor.execute(() -> {
            try {
                final Uri treeUri = Uri.parse(treeUriStr);
                ensureCacheTree(treeUriStr);
                ensureSafDirectory(appCtx.getContentResolver(), treeUri, cleanRel);
            } catch (Throwable ignored) {
            }
        });
    }

    static void queueDeletePath(Context ctx, String treeUriStr, String localRootStr, String relPath) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty() || relPath == null || relPath.isEmpty()) {
            return;
        }
        final Context appCtx = ctx.getApplicationContext();
        final String cleanRel = normalizeRelPath(relPath);
        if (cleanRel.isEmpty()) {
            return;
        }
        sExecutor.execute(() -> {
            try {
                final Uri treeUri = Uri.parse(treeUriStr);
                final ContentResolver cr = appCtx.getContentResolver();
                ensureCacheTree(treeUriStr);
                final String rootDocId = DocumentsContract.getTreeDocumentId(treeUri);
                final String targetDocId = findDocIdByRelPath(cr, treeUri, rootDocId, cleanRel);
                if (targetDocId != null) {
                    DocumentsContract.deleteDocument(cr, DocumentsContract.buildDocumentUriUsingTree(treeUri, targetDocId));
                }
                evictCachePrefix(cleanRel);
                Map<String, Long> manifest = loadManifest(localRootStr, treeUriStr);
                boolean changed = manifest.remove(cleanRel) != null;
                final String prefix = cleanRel + "/";
                for (Iterator<Map.Entry<String, Long>> it = manifest.entrySet().iterator(); it.hasNext(); ) {
                    if (it.next().getKey().startsWith(prefix)) {
                        it.remove();
                        changed = true;
                    }
                }
                if (changed) {
                    saveManifest(localRootStr, treeUriStr, manifest);
                }
            } catch (Throwable ignored) {
            }
        });
    }

    static void queueRenameProject(Context ctx, String treeUriStr, String localRootStr, String oldProj, String newProj) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty()) {
            return;
        }
        final Context appCtx = ctx.getApplicationContext();
        sExecutor.execute(() -> {
            try {
                final Uri treeUri = Uri.parse(treeUriStr);
                final ContentResolver cr = appCtx.getContentResolver();
                ensureCacheTree(treeUriStr);
                final String rootDocId = DocumentsContract.getTreeDocumentId(treeUri);
                final String oldRel = "projects/" + oldProj;
                final String newRel = "projects/" + newProj;
                final String oldDocId = findDocIdByRelPath(cr, treeUri, rootDocId, oldRel);
                final String existingNewDocId = findDocIdByRelPath(cr, treeUri, rootDocId, newRel);
                if (oldDocId != null && existingNewDocId == null) {
                    Uri oldUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, oldDocId);
                    Uri renamed = DocumentsContract.renameDocument(cr, oldUri, newProj);
                    evictCachePrefix(oldRel);
                    if (renamed != null) {
                        syncDirectoryRecursive(cr, treeUri, new File(localRootStr, newRel), newRel);
                        return;
                    }
                }
                if (oldDocId != null) {
                    DocumentsContract.deleteDocument(cr, DocumentsContract.buildDocumentUriUsingTree(treeUri, oldDocId));
                }
                evictCachePrefix(oldRel);
                evictCachePrefix(newRel);
                syncDirectoryRecursive(cr, treeUri, new File(localRootStr, newRel), newRel);
            } catch (Throwable ignored) {
            }
        });
    }

    static void queueSync(Context ctx, String treeUriStr, String localRootStr, boolean isInitialLink) {
        if (ctx == null || treeUriStr == null || treeUriStr.isEmpty() || localRootStr == null || localRootStr.isEmpty()) {
            return;
        }
        final Context appCtx = ctx.getApplicationContext();
        sExecutor.execute(() -> {
            if (!hasPersistedTreePermission(appCtx, treeUriStr)) {
                ProjectNoteActivity.notifySafSyncCompleted(false, false,
                        "外部存储文件夹访问权限已失效，将继续使用应用本地目录");
                return;
            }
            try {
                ensureCacheTree(treeUriStr);
                final Uri treeUri = Uri.parse(treeUriStr);
                final ContentResolver cr = appCtx.getContentResolver();
                final String rootDocId = DocumentsContract.getTreeDocumentId(treeUri);
                sDirDocCache.put("", rootDocId);

                final Map<String, SafNode> safNodes = scanSafTree(cr, treeUri, rootDocId);
                final Map<String, Long> manifest = loadManifest(localRootStr, treeUriStr);
                final File localRoot = new File(localRootStr);

                boolean safHasData = false;
                boolean safHasNoteWelcome = false;
                for (SafNode node : safNodes.values()) {
                    if (node.isDir) {
                        continue;
                    }
                    if ("_state.json".equals(node.relPath)
                            || (node.relPath.startsWith("projects/") && node.relPath.endsWith(".md"))) {
                        safHasData = true;
                    }
                    if ("projects/项目便签/note_welcome.md".equals(node.relPath)) {
                        safHasNoteWelcome = true;
                    }
                }

                final boolean localOnlyStarter = isInitialLink && safHasData && isLocalFreshStarter(localRoot);
                boolean dataChanged = false;

                if (localOnlyStarter && !safHasNoteWelcome) {
                    File welcome = new File(localRoot, "projects/项目便签/note_welcome.md");
                    if (welcome.exists()) {
                        welcome.delete();
                        dataChanged = true;
                    }
                }

                // 1. Pull new or externally updated files from SAF -> Local
                for (SafNode node : safNodes.values()) {
                    if (node.isDir || !shouldSyncRelPath(node.relPath, node.size)) {
                        continue;
                    }
                    final File localFile = new File(localRoot, node.relPath);
                    final boolean localExists = localFile.isFile();
                    final Long prevSafMod = manifest.get(node.relPath);
                    final boolean safChangedSinceSync = (prevSafMod == null) || (node.lastModified > prevSafMod + 1000L);
                    final boolean shouldPull;
                    if (!localExists) {
                        shouldPull = true;
                    } else if (localOnlyStarter) {
                        shouldPull = true;
                    } else if (node.relPath.startsWith("assets/")) {
                        shouldPull = false;
                    } else {
                        shouldPull = safChangedSinceSync && node.lastModified > localFile.lastModified() + 1500L;
                    }

                    if (shouldPull) {
                        if (downloadSafFileToLocal(cr, treeUri, node.docId, localFile, node.lastModified)) {
                            manifest.put(node.relPath, node.lastModified);
                            if (!node.relPath.startsWith(".history/")) {
                                dataChanged = true;
                            }
                        }
                    } else {
                        manifest.put(node.relPath, node.lastModified);
                    }
                }

                // 2. Push missing or locally newer files from Local -> SAF
                final Map<String, File> localFiles = collectLocalSyncFiles(localRoot);
                for (Map.Entry<String, File> e : localFiles.entrySet()) {
                    final String rel = e.getKey();
                    final File f = e.getValue();
                    if (!shouldSyncRelPath(rel, f.length())) {
                        continue;
                    }
                    final SafNode safNode = safNodes.get(rel);
                    final boolean shouldPush = (safNode == null)
                            || (!localOnlyStarter && !rel.startsWith("assets/") && f.lastModified() > safNode.lastModified + 1500L);
                    if (shouldPush) {
                        final long newSafMod = putLocalFileToSaf(cr, treeUri, rel, f);
                        if (newSafMod > 0) {
                            manifest.put(rel, newSafMod);
                        }
                    }
                }

                saveManifest(localRootStr, treeUriStr, manifest);

                if (isInitialLink) {
                    ProjectNoteActivity.notifySafSyncCompleted(true, dataChanged,
                            dataChanged ? "已连接外部存储文件夹并导入/同步便签"
                                        : "已连接外部存储文件夹并完成数据同步");
                } else if (dataChanged) {
                    ProjectNoteActivity.notifySafSyncCompleted(true, true, "已从外部存储文件夹同步最新便签");
                }
            } catch (Throwable t) {
                ProjectNoteActivity.notifySafSyncCompleted(false, false,
                        "外部存储同步出现异常，当前本地数据不受影响");
            }
        });
    }

    static void flushPending(long timeoutMs) {
        try {
            Future<?> barrier = sExecutor.submit(() -> {
            });
            barrier.get(Math.max(100L, timeoutMs), TimeUnit.MILLISECONDS);
        } catch (Throwable ignored) {
        }
    }

    private static boolean shouldSyncRelPath(String rel, long sizeBytes) {
        if (rel == null || rel.isEmpty() || rel.contains("..")) {
            return false;
        }
        final String name = rel.substring(rel.lastIndexOf('/') + 1);
        if (name.startsWith(".~") || name.endsWith(".tmp") || ".DS_Store".equals(name)) {
            return false;
        }
        if (".nomedia".equals(name)) {
            return false;
        }
        if ("_state.json".equals(rel)
                || "_tombstones.json".equals(rel)
                || "_project_tombstones.json".equals(rel)) {
            return true;
        }
        if (rel.startsWith("projects/") || rel.startsWith("assets/")) {
            return true;
        }
        if (rel.startsWith(".history/")) {
            return sizeBytes <= MAX_HISTORY_SYNC_BYTES;
        }
        return false;
    }

    private static boolean isLocalFreshStarter(File localRoot) {
        File projRoot = new File(localRoot, "projects");
        if (!projRoot.isDirectory()) {
            return true;
        }
        int mdCount = 0;
        boolean hasWelcome = false;
        File[] projects = projRoot.listFiles();
        if (projects != null) {
            for (File p : projects) {
                if (!p.isDirectory()) {
                    continue;
                }
                File[] files = p.listFiles();
                if (files == null) {
                    continue;
                }
                for (File f : files) {
                    if (f.isFile() && f.getName().endsWith(".md")) {
                        mdCount++;
                        if ("项目便签".equals(p.getName()) && "note_welcome.md".equals(f.getName())) {
                            hasWelcome = true;
                        }
                    }
                }
            }
        }
        return mdCount == 0 || (mdCount == 1 && hasWelcome);
    }

    private static Map<String, File> collectLocalSyncFiles(File localRoot) {
        Map<String, File> out = new HashMap<>();
        for (String top : new String[]{"_state.json", "_tombstones.json", "_project_tombstones.json"}) {
            File f = new File(localRoot, top);
            if (f.isFile()) {
                out.put(top, f);
            }
        }
        for (String dirName : new String[]{"assets", "projects", ".history"}) {
            collectLocalDir(new File(localRoot, dirName), dirName, out);
        }
        return out;
    }

    private static void collectLocalDir(File dir, String relPrefix, Map<String, File> out) {
        if (!dir.isDirectory()) {
            return;
        }
        File[] children = dir.listFiles();
        if (children == null) {
            return;
        }
        for (File c : children) {
            String rel = relPrefix + "/" + c.getName();
            if (c.isDirectory()) {
                collectLocalDir(c, rel, out);
            } else if (c.isFile()) {
                out.put(rel, c);
            }
        }
    }

    private static void syncDirectoryRecursive(ContentResolver cr, Uri treeUri, File localDir, String relPrefix) {
        if (!localDir.isDirectory()) {
            return;
        }
        ensureSafDirectory(cr, treeUri, relPrefix);
        File[] children = localDir.listFiles();
        if (children == null) {
            return;
        }
        for (File c : children) {
            String rel = relPrefix + "/" + c.getName();
            if (c.isDirectory()) {
                syncDirectoryRecursive(cr, treeUri, c, rel);
            } else if (c.isFile() && shouldSyncRelPath(rel, c.length())) {
                putLocalFileToSaf(cr, treeUri, rel, c);
            }
        }
    }

    private static Map<String, SafNode> scanSafTree(ContentResolver cr, Uri treeUri, String rootDocId) {
        Map<String, SafNode> out = new HashMap<>();
        ArrayDeque<SafNode> queue = new ArrayDeque<>();
        queue.add(new SafNode("", rootDocId, true, 0L, 0L));

        final String[] proj = new String[]{
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_LAST_MODIFIED,
                DocumentsContract.Document.COLUMN_SIZE
        };

        while (!queue.isEmpty()) {
            SafNode cur = queue.poll();
            Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, cur.docId);
            try (Cursor c = cr.query(childrenUri, proj, null, null, null)) {
                if (c == null) {
                    continue;
                }
                while (c.moveToNext()) {
                    String childId = c.getString(0);
                    String name = c.getString(1);
                    String mime = c.getString(2);
                    long lastMod = c.isNull(3) ? 0L : c.getLong(3);
                    long size = c.isNull(4) ? 0L : c.getLong(4);
                    if (childId == null || name == null || name.isEmpty()) {
                        continue;
                    }
                    boolean isDir = DocumentsContract.Document.MIME_TYPE_DIR.equals(mime);
                    String rel = cur.relPath.isEmpty() ? name : (cur.relPath + "/" + name);
                    if (isDir) {
                        if ("".equals(cur.relPath)
                                && !("projects".equals(name) || "assets".equals(name) || ".history".equals(name))) {
                            continue;
                        }
                        sDirDocCache.put(rel, childId);
                        queue.add(new SafNode(rel, childId, true, lastMod, size));
                    } else if (shouldSyncRelPath(rel, size)) {
                        out.put(rel, new SafNode(rel, childId, false, lastMod, size));
                    }
                }
            } catch (Throwable ignored) {
            }
        }
        return out;
    }

    private static String ensureSafDirectory(ContentResolver cr, Uri treeUri, String relDir) {
        final String clean = normalizeRelPath(relDir);
        final String rootDocId = DocumentsContract.getTreeDocumentId(treeUri);
        if (clean.isEmpty()) {
            sDirDocCache.put("", rootDocId);
            return rootDocId;
        }
        String cached = sDirDocCache.get(clean);
        if (cached != null) {
            return cached;
        }

        String curDocId = rootDocId;
        sDirDocCache.put("", rootDocId);
        StringBuilder acc = new StringBuilder();
        String[] parts = clean.split("/");
        for (String part : parts) {
            if (part.isEmpty()) {
                continue;
            }
            if (acc.length() > 0) {
                acc.append('/');
            }
            acc.append(part);
            String accStr = acc.toString();
            String hit = sDirDocCache.get(accStr);
            if (hit != null) {
                curDocId = hit;
                continue;
            }
            String existing = findChildDocId(cr, treeUri, curDocId, part, true);
            if (existing == null) {
                Uri parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, curDocId);
                Uri created = createExactDocument(cr, parentUri, DocumentsContract.Document.MIME_TYPE_DIR, part);
                if (created == null) {
                    return null;
                }
                existing = DocumentsContract.getDocumentId(created);
            }
            sDirDocCache.put(accStr, existing);
            curDocId = existing;
        }
        return curDocId;
    }

    private static long putLocalFileToSaf(ContentResolver cr, Uri treeUri, String relPath, File localFile) {
        final int slash = relPath.lastIndexOf('/');
        final String parentRel = (slash > 0) ? relPath.substring(0, slash) : "";
        final String fileName = (slash >= 0) ? relPath.substring(slash + 1) : relPath;
        final String parentDocId = ensureSafDirectory(cr, treeUri, parentRel);
        if (parentDocId == null) {
            return -1L;
        }

        String fileDocId = findChildDocId(cr, treeUri, parentDocId, fileName, false);
        Uri fileUri;
        if (fileDocId != null) {
            fileUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, fileDocId);
        } else {
            Uri parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocId);
            fileUri = createExactDocument(cr, parentUri, "application/octet-stream", fileName);
            if (fileUri == null) {
                return -1L;
            }
        }

        try (InputStream in = new FileInputStream(localFile);
             OutputStream out = openTruncatedOutputStream(cr, fileUri)) {
            if (out == null) {
                return -1L;
            }
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            out.flush();
        } catch (Throwable t) {
            return -1L;
        }
        long mod = queryLastModified(cr, fileUri);
        return mod > 0 ? mod : localFile.lastModified();
    }

    private static OutputStream openTruncatedOutputStream(ContentResolver cr, Uri uri) throws Exception {
        try {
            return cr.openOutputStream(uri, "wt");
        } catch (UnsupportedOperationException | IllegalArgumentException e) {
            try {
                return cr.openOutputStream(uri, "rwt");
            } catch (Exception e2) {
                return cr.openOutputStream(uri, "w");
            }
        }
    }

    private static boolean downloadSafFileToLocal(ContentResolver cr,
                                                  Uri treeUri,
                                                  String docId,
                                                  File dstFile,
                                                  long safLastMod) {
        File parent = dstFile.getParentFile();
        if (parent != null && !parent.exists()) {
            parent.mkdirs();
        }
        File tmpFile = new File(parent, "." + dstFile.getName() + ".saf_tmp");
        Uri docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId);
        try (InputStream in = cr.openInputStream(docUri);
             OutputStream out = new FileOutputStream(tmpFile)) {
            if (in == null) {
                return false;
            }
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            out.flush();
        } catch (Throwable t) {
            tmpFile.delete();
            return false;
        }
        if (dstFile.exists() && !dstFile.delete()) {
            tmpFile.delete();
            return false;
        }
        if (!tmpFile.renameTo(dstFile)) {
            tmpFile.delete();
            return false;
        }
        if (safLastMod > 0) {
            dstFile.setLastModified(safLastMod);
        }
        return true;
    }

    private static Uri createExactDocument(ContentResolver cr, Uri parentDocUri, String mimeType, String displayName) {
        try {
            Uri created = DocumentsContract.createDocument(cr, parentDocUri, mimeType, displayName);
            if (created == null) {
                return null;
            }
            if (!DocumentsContract.Document.MIME_TYPE_DIR.equals(mimeType)) {
                String actual = queryDisplayName(cr, created);
                if (actual != null && !actual.equals(displayName)) {
                    try {
                        Uri renamed = DocumentsContract.renameDocument(cr, created, displayName);
                        if (renamed != null) {
                            created = renamed;
                        }
                    } catch (Throwable ignored) {
                    }
                }
            }
            return created;
        } catch (Throwable t) {
            return null;
        }
    }

    private static String findDocIdByRelPath(ContentResolver cr, Uri treeUri, String rootDocId, String relPath) {
        final String clean = normalizeRelPath(relPath);
        if (clean.isEmpty()) {
            return rootDocId;
        }
        String cached = sDirDocCache.get(clean);
        if (cached != null) {
            return cached;
        }
        String curDocId = rootDocId;
        String[] parts = clean.split("/");
        for (int i = 0; i < parts.length; ++i) {
            String part = parts[i];
            if (part.isEmpty()) {
                continue;
            }
            boolean wantDir = (i < parts.length - 1);
            String found = findChildDocId(cr, treeUri, curDocId, part, wantDir ? Boolean.TRUE : null);
            if (found == null) {
                return null;
            }
            curDocId = found;
        }
        return curDocId;
    }

    private static String findChildDocId(ContentResolver cr,
                                         Uri treeUri,
                                         String parentDocId,
                                         String name,
                                         Boolean wantDirOrNull) {
        Uri childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId);
        try (Cursor c = cr.query(childrenUri,
                new String[]{
                        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE
                }, null, null, null)) {
            if (c == null) {
                return null;
            }
            while (c.moveToNext()) {
                String cId = c.getString(0);
                String cName = c.getString(1);
                String cMime = c.getString(2);
                if (name.equals(cName)) {
                    if (wantDirOrNull != null) {
                        boolean isDir = DocumentsContract.Document.MIME_TYPE_DIR.equals(cMime);
                        if (isDir != wantDirOrNull) {
                            continue;
                        }
                    }
                    return cId;
                }
            }
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static String queryDisplayName(ContentResolver cr, Uri docUri) {
        try (Cursor c = cr.query(docUri, new String[]{DocumentsContract.Document.COLUMN_DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                return c.getString(0);
            }
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static long queryLastModified(ContentResolver cr, Uri docUri) {
        try (Cursor c = cr.query(docUri, new String[]{DocumentsContract.Document.COLUMN_LAST_MODIFIED}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) {
                return c.getLong(0);
            }
        } catch (Throwable ignored) {
        }
        return -1L;
    }

    private static String normalizeRelPath(String rel) {
        String p = rel.replace('\\', '/');
        while (p.startsWith("/")) {
            p = p.substring(1);
        }
        while (p.endsWith("/")) {
            p = p.substring(0, p.length() - 1);
        }
        return p;
    }

    private static void evictCachePrefix(String rel) {
        sDirDocCache.remove(rel);
        final String prefix = rel + "/";
        for (Iterator<String> it = sDirDocCache.keySet().iterator(); it.hasNext(); ) {
            if (it.next().startsWith(prefix)) {
                it.remove();
            }
        }
    }

    private static File manifestFile(String localRootStr, String treeUriStr) {
        File rootParent = new File(localRootStr).getParentFile();
        if (rootParent == null) {
            rootParent = new File(localRootStr);
        }
        String suffix = "default";
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-1");
            byte[] dig = md.digest(treeUriStr.getBytes(StandardCharsets.UTF_8));
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 6 && i < dig.length; ++i) {
                sb.append(String.format("%02x", dig[i] & 0xff));
            }
            suffix = sb.toString();
        } catch (Throwable ignored) {
        }
        return new File(rootParent, "saf_manifest_" + suffix + ".json");
    }

    private static Map<String, Long> loadManifest(String localRootStr, String treeUriStr) {
        Map<String, Long> out = new HashMap<>();
        File mf = manifestFile(localRootStr, treeUriStr);
        if (!mf.isFile()) {
            return out;
        }
        try (FileInputStream in = new FileInputStream(mf)) {
            ByteArrayOutputStream bos = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) {
                bos.write(buf, 0, n);
            }
            JSONObject obj = new JSONObject(bos.toString(StandardCharsets.UTF_8.name()));
            for (Iterator<String> it = obj.keys(); it.hasNext(); ) {
                String k = it.next();
                out.put(k, obj.optLong(k, 0L));
            }
        } catch (Throwable ignored) {
        }
        return out;
    }

    private static void saveManifest(String localRootStr, String treeUriStr, Map<String, Long> data) {
        File mf = manifestFile(localRootStr, treeUriStr);
        try {
            JSONObject obj = new JSONObject();
            for (Map.Entry<String, Long> e : data.entrySet()) {
                obj.put(e.getKey(), e.getValue());
            }
            byte[] bytes = obj.toString().getBytes(StandardCharsets.UTF_8);
            File tmp = new File(mf.getParentFile(), "." + mf.getName() + ".tmp");
            try (FileOutputStream out = new FileOutputStream(tmp)) {
                out.write(bytes);
                out.flush();
            }
            if (mf.exists()) {
                mf.delete();
            }
            tmp.renameTo(mf);
        } catch (Throwable ignored) {
        }
    }
}
