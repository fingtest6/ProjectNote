package top.rdu.stzr.projectnote;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.DisplayCutout;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;

import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import org.qtproject.qt.android.bindings.QtActivity;

import java.util.List;

public class ProjectNoteActivity extends QtActivity {
    private boolean mDarkTheme = false;
    private boolean mCreated = false;
    private boolean mUpdatingWindow = false;
    private int mCanvasColor = 0xFFF4F6FA;
    private volatile int[] mCachedInsetsDp = new int[]{0, 0, 0, 0, 0, 0, 0};

    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        mCreated = true;
        enforceEdgeToEdge();
        installInsetsTracker();
        final View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor != null) {
            decor.post(() -> {
                enforceEdgeToEdge();
                recomputeSafeInsets(ViewCompat.getRootWindowInsets(decor));
            });
        }
    }

    @Override
    protected void onPostCreate(Bundle savedInstanceState) {
        super.onPostCreate(savedInstanceState);
        enforceEdgeToEdge();
    }

    @Override
    protected void onResume() {
        super.onResume();
        enforceEdgeToEdge();
    }

    @Override
    protected void onStop() {
        super.onStop();
        SafStorageBridge.flushPending(800L);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == SafStorageBridge.REQ_CODE_PICK_STORAGE_TREE) {
            SafStorageBridge.handleActivityResult(this, resultCode, data);
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && mCreated) {
            enforceEdgeToEdge();
            final View decor = getWindow() != null ? getWindow().peekDecorView() : null;
            if (decor != null) {
                decor.post(() -> recomputeSafeInsets(ViewCompat.getRootWindowInsets(decor)));
            }
        }
    }

    @Override
    public void onWindowAttributesChanged(WindowManager.LayoutParams params) {
        super.onWindowAttributesChanged(params);
        // Activity.attach() invokes setSoftInputMode() before WindowManager and Theme are attached;
        // calling getDecorView() here prematurely inflates screen_toolbar and crashes on HyperOS.
        if (!mCreated || mUpdatingWindow || params == null || isFinishing() || isDestroyed()) {
            return;
        }
        final int targetCutout = targetCutoutMode();
        if (targetCutout >= 0 && params.layoutInDisplayCutoutMode != targetCutout) {
            final View decor = getWindow() != null ? getWindow().peekDecorView() : null;
            if (decor != null) {
                decor.post(this::enforceEdgeToEdge);
            }
        }
    }

    private static int targetCutoutMode() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            return WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        return -1;
    }

    private void installInsetsTracker() {
        final Window window = getWindow();
        if (window == null) {
            return;
        }
        final View decor = window.getDecorView();
        if (decor == null) {
            return;
        }
        ViewCompat.setOnApplyWindowInsetsListener(decor, (v, insets) -> {
            recomputeSafeInsets(insets);
            return ViewCompat.onApplyWindowInsets(v, insets);
        });
        decor.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) ->
                recomputeSafeInsets(ViewCompat.getRootWindowInsets(decor)));
        decor.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
            if (mCreated && !isFinishing() && !isDestroyed()) {
                recomputeSafeInsets(ViewCompat.getRootWindowInsets(decor));
            }
        });
    }

    private void enforceEdgeToEdge() {
        final Window window = getWindow();
        if (window == null || !mCreated || mUpdatingWindow || isFinishing() || isDestroyed()) {
            return;
        }
        mUpdatingWindow = true;
        try {
            WindowCompat.enableEdgeToEdge(window);
            WindowCompat.setDecorFitsSystemWindows(window, false);

            final int targetCutout = targetCutoutMode();
            if (targetCutout >= 0) {
                final WindowManager.LayoutParams lp = window.getAttributes();
                if (lp.layoutInDisplayCutoutMode != targetCutout) {
                    lp.layoutInDisplayCutoutMode = targetCutout;
                    window.setAttributes(lp);
                }
            }

            applyLegacyBarColors(window);

            final View decor = window.peekDecorView();
            if (decor != null) {
                decor.setBackground(new ColorDrawable(mCanvasColor));
                final WindowInsetsControllerCompat ctrl = WindowCompat.getInsetsController(window, decor);
                if (ctrl != null) {
                    ctrl.setAppearanceLightStatusBars(!mDarkTheme);
                    ctrl.setAppearanceLightNavigationBars(!mDarkTheme);
                }
                decor.requestApplyInsets();
            }
        } finally {
            mUpdatingWindow = false;
        }
    }

    @SuppressWarnings("deprecation")
    private static void applyLegacyBarColors(Window window) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.setStatusBarContrastEnforced(false);
            window.setNavigationBarContrastEnforced(false);
        }
        if (Build.VERSION.SDK_INT < 35) {
            window.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
            window.clearFlags(WindowManager.LayoutParams.FLAG_TRANSLUCENT_STATUS
                    | WindowManager.LayoutParams.FLAG_TRANSLUCENT_NAVIGATION);
            window.setStatusBarColor(Color.TRANSPARENT);
            window.setNavigationBarColor(Color.TRANSPARENT);
        }
    }

    private View resolveActiveQtWindowView() {
        final View content = findViewById(android.R.id.content);
        if (!(content instanceof ViewGroup)) {
            return content;
        }
        final ViewGroup contentGroup = (ViewGroup) content;
        View qtRoot = null;
        for (int i = 0; i < contentGroup.getChildCount(); ++i) {
            final View child = contentGroup.getChildAt(i);
            if (child != null && child.getVisibility() == View.VISIBLE
                    && child.getWidth() > 0 && child.getHeight() > 0) {
                qtRoot = child;
                break;
            }
        }
        if (qtRoot == null) {
            return content;
        }
        // In Qt 6 Android, qtRoot is QtRootLayout (full-screen MATCH_PARENT), while top-level
        // QtWindow children inside QtRootLayout carry the actual QWindow position/availableGeometry.
        if (qtRoot instanceof ViewGroup) {
            final ViewGroup rootGroup = (ViewGroup) qtRoot;
            View bestWindow = null;
            long bestArea = 0;
            for (int i = 0; i < rootGroup.getChildCount(); ++i) {
                final View child = rootGroup.getChildAt(i);
                if (child instanceof ViewGroup && child.getVisibility() == View.VISIBLE
                        && child.getWidth() > 0 && child.getHeight() > 0) {
                    final long area = (long) child.getWidth() * child.getHeight();
                    if (area >= bestArea) {
                        bestArea = area;
                        bestWindow = child;
                    }
                }
            }
            if (bestWindow != null) {
                return bestWindow;
            }
        }
        return qtRoot;
    }

    private void recomputeSafeInsets(WindowInsetsCompat rootInsets) {
        final Window window = getWindow();
        if (window == null || !mCreated) {
            return;
        }
        final View decor = window.peekDecorView();
        if (decor == null || decor.getWidth() <= 0 || decor.getHeight() <= 0) {
            return;
        }
        if (rootInsets == null) {
            rootInsets = ViewCompat.getRootWindowInsets(decor);
            if (rootInsets == null) {
                return;
            }
        }

        View refView = resolveActiveQtWindowView();
        if (refView == null || refView.getWidth() <= 0 || refView.getHeight() <= 0) {
            refView = decor;
        }

        final int[] decorLoc = new int[]{0, 0};
        final int[] refLoc = new int[]{0, 0};
        decor.getLocationOnScreen(decorLoc);
        refView.getLocationOnScreen(refLoc);

        final int shiftLeft = Math.max(0, refLoc[0] - decorLoc[0]);
        final int shiftTop = Math.max(0, refLoc[1] - decorLoc[1]);
        final int shiftRight = Math.max(0, (decorLoc[0] + decor.getWidth()) - (refLoc[0] + refView.getWidth()));
        final int shiftBottom = Math.max(0, (decorLoc[1] + decor.getHeight()) - (refLoc[1] + refView.getHeight()));

        final Insets sys = rootInsets.getInsets(WindowInsetsCompat.Type.systemBars());
        final Insets all = rootInsets.getInsets(WindowInsetsCompat.Type.systemBars() | WindowInsetsCompat.Type.displayCutout());
        final Insets ime = rootInsets.getInsets(WindowInsetsCompat.Type.ime());
        final boolean imeVisible = rootInsets.isVisible(WindowInsetsCompat.Type.ime()) || ime.bottom > sys.bottom;

        final int topPx = Math.max(0, Math.max(sys.top, all.top) - shiftTop);
        final int bottomPx = Math.max(0, Math.max(sys.bottom, all.bottom) - shiftBottom);
        final int leftPx = Math.max(0, all.left - shiftLeft);
        final int rightPx = Math.max(0, all.right - shiftRight);
        final int imeBottomPx = imeVisible ? Math.max(0, ime.bottom - shiftBottom) : 0;

        final DisplayMetrics dm = getResources().getDisplayMetrics();
        final float density = dm != null && dm.density > 0.0f ? dm.density : 1.0f;

        int headerCutLeftPx = Math.max(0, sys.left - shiftLeft);
        int headerCutRightPx = Math.max(0, sys.right - shiftRight);
        final int headerBottomInScreen = refLoc[1] + topPx + Math.round(56.0f * density);
        final WindowInsets rawInsets = decor.getRootWindowInsets();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && rawInsets != null) {
            final DisplayCutout dc = rawInsets.getDisplayCutout();
            if (dc != null) {
                final List<Rect> rects = dc.getBoundingRects();
                final int midX = refLoc[0] + refView.getWidth() / 2;
                for (Rect r : rects) {
                    if (r.top < headerBottomInScreen && r.bottom > refLoc[1]) {
                        if (r.right <= midX && r.left <= refLoc[0] + Math.round(96.0f * density)) {
                            headerCutLeftPx = Math.max(headerCutLeftPx, r.right - refLoc[0]);
                        } else if (r.left >= midX && r.right >= refLoc[0] + refView.getWidth() - Math.round(96.0f * density)) {
                            headerCutRightPx = Math.max(headerCutRightPx, (refLoc[0] + refView.getWidth()) - r.left);
                        }
                    }
                }
            }
        }

        mCachedInsetsDp = new int[]{
            Math.round(leftPx / density),
            Math.round(topPx / density),
            Math.round(rightPx / density),
            Math.round(bottomPx / density),
            Math.round(headerCutLeftPx / density),
            Math.round(headerCutRightPx / density),
            Math.round(imeBottomPx / density)
        };
    }

    public static void syncSystemBarTheme(Context ctx, final boolean isDark, final int canvasArgb) {
        if (!(ctx instanceof Activity)) {
            return;
        }
        final Activity act = (Activity) ctx;
        act.runOnUiThread(() -> {
            if (act instanceof ProjectNoteActivity) {
                final ProjectNoteActivity pna = (ProjectNoteActivity) act;
                pna.mDarkTheme = isDark;
                pna.mCanvasColor = canvasArgb;
                pna.enforceEdgeToEdge();
            } else if (act.getWindow() != null) {
                final View decor = act.getWindow().getDecorView();
                if (decor != null) {
                    final WindowInsetsControllerCompat ctrl = WindowCompat.getInsetsController(act.getWindow(), decor);
                    if (ctrl != null) {
                        ctrl.setAppearanceLightStatusBars(!isDark);
                        ctrl.setAppearanceLightNavigationBars(!isDark);
                    }
                }
            }
        });
    }

    public static int[] getEffectiveSafeInsetsDp(Context ctx) {
        if (ctx instanceof ProjectNoteActivity) {
            return ((ProjectNoteActivity) ctx).mCachedInsetsDp;
        }
        return new int[]{0, 0, 0, 0, 0, 0, 0};
    }

    public static void pickStorageFolder(Context ctx) {
        SafStorageBridge.pickStorageFolder(ctx);
    }

    public static void safQueuePutFile(Context ctx, String treeUri, String localRoot, String relPath) {
        SafStorageBridge.queuePutFile(ctx, treeUri, localRoot, relPath);
    }

    public static void safQueueEnsureDir(Context ctx, String treeUri, String relDir) {
        SafStorageBridge.queueEnsureDir(ctx, treeUri, relDir);
    }

    public static void safQueueDeletePath(Context ctx, String treeUri, String localRoot, String relPath) {
        SafStorageBridge.queueDeletePath(ctx, treeUri, localRoot, relPath);
    }

    public static void safQueueRenameProject(Context ctx, String treeUri, String localRoot, String oldProj, String newProj) {
        SafStorageBridge.queueRenameProject(ctx, treeUri, localRoot, oldProj, newProj);
    }

    public static void safQueueSync(Context ctx, String treeUri, String localRoot, boolean isInitialLink) {
        SafStorageBridge.queueSync(ctx, treeUri, localRoot, isInitialLink);
    }

    public static boolean safHasPermission(Context ctx, String treeUri) {
        return SafStorageBridge.hasPersistedTreePermission(ctx, treeUri);
    }

    public static void safClearCache() {
        SafStorageBridge.clearCache();
    }

    static void notifySafFolderPicked(boolean ok, String treeUri, String displayPath) {
        try {
            nativeOnSafFolderPicked(ok, treeUri, displayPath);
        } catch (UnsatisfiedLinkError ignored) {
        }
    }

    static void notifySafSyncCompleted(boolean ok, boolean dataChanged, String message) {
        try {
            nativeOnSafSyncCompleted(ok, dataChanged, message);
        } catch (UnsatisfiedLinkError ignored) {
        }
    }

    private static native void nativeOnSafFolderPicked(boolean ok, String treeUri, String displayPath);

    private static native void nativeOnSafSyncCompleted(boolean ok, boolean dataChanged, String message);
}
