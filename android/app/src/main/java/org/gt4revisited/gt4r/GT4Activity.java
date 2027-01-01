package org.gt4revisited.gt4r;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.util.SparseArray;
import android.view.InputDevice;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.ConnectException;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import javax.net.ssl.SSLException;

import org.gt3revisited.gt3r.GT3Activity;

/** GT4 R-Spec's activity on the shared engine's SDL activity. */
public class GT4Activity extends GT3Activity {
    @Override
    protected String joinLinkScheme() {
        return "gt4r";
    }

    @Override
    protected Class<?> deviceTestActivity() {
        return GT4DeviceTestActivity.class;
    }

    /**
     * Whether the gamepad of this name is an external one on a handheld console: the console has controls of its own, or is
     * shown on a second screen (its dock's, which may hide them). A phone in a clip-on controller is neither. Called from the
     * engine's input (patches/engine/zzzzz-android-dock-pads.patch): the console's own motor stays still then.
     */
    public boolean drivenFromOutside(String name) {
        if (Build.VERSION.SDK_INT < 29) return secondScreen();
        boolean external = false, own = false;
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device == null || device.isVirtual() || !device.supportsSource(InputDevice.SOURCE_GAMEPAD)) continue;
            if (!device.isExternal()) own = true;
            else if (name.equals(device.getName())) external = true;
        }
        return secondScreen() || (external && own);
    }

    private boolean secondScreen() {
        DisplayManager displays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        return displays != null && displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).length > 0;
    }

    // The mod store's downloads (src/gt4r/store/http_android.cpp), each on a thread of the game's; HttpsURLConnection checks the
    // site's certificate against the system's. The manifest allows no plain HTTP.

    private static final class StorePage {
        HttpURLConnection connection;
        InputStream in;
        String head = "", error = "";
    }

    private final SparseArray<StorePage> storePages = new SparseArray<>();
    private int storeNext = 1;

    private StorePage storePage(int id) {
        synchronized (storePages) {
            return storePages.get(id);
        }
    }

    /** Asks for a page, or sends it a JSON text (post, "" none), and waits for the answer's headers; its number, for the methods below. */
    public int storeOpen(String url, String agent, long from, int connectMs, int readMs, String post) {
        StorePage page = new StorePage();
        int id;
        synchronized (storePages) {
            id = storeNext++;
            storePages.put(id, page);
        }
        try {
            HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
            page.connection = c;
            c.setConnectTimeout(connectMs);
            c.setReadTimeout(readMs);
            c.setRequestProperty("User-Agent", agent);
            c.setRequestProperty("Accept-Encoding", "identity"); // (the length told is the file's)
            if (from > 0) c.setRequestProperty("Range", "bytes=" + from + "-");
            if (!post.isEmpty()) {
                byte[] body = post.getBytes(StandardCharsets.UTF_8);
                c.setDoOutput(true); // (POST)
                c.setRequestProperty("Content-Type", "application/json");
                c.setFixedLengthStreamingMode(body.length);
                try (OutputStream out = c.getOutputStream()) {
                    out.write(body);
                }
            }
            int status = c.getResponseCode();
            String cursor = c.getHeaderField("x-gtmods-next-cursor");
            page.in = status < 400 ? c.getInputStream() : c.getErrorStream();
            page.head = status + " " + c.getHeaderFieldLong("Content-Length", -1) + " " + (cursor == null ? "" : cursor);
        } catch (Exception e) {
            page.error = storeFailure(e);
        }
        return id;
    }

    /** "status length cursor", "" when there was no answer. */
    public String storeHead(int id) {
        StorePage page = storePage(id);
        return page == null ? "" : page.head;
    }

    public String storeError(int id) {
        StorePage page = storePage(id);
        return page == null ? "" : page.error;
    }

    /** The next piece of the answer, null at its end or when it broke off (storeError). */
    public byte[] storeRead(int id) {
        StorePage page = storePage(id);
        if (page == null || page.in == null) return null;
        try {
            byte[] piece = new byte[64 * 1024];
            int n = page.in.read(piece);
            return n < 0 ? null : n == piece.length ? piece : Arrays.copyOf(piece, n);
        } catch (Exception e) {
            page.error = storeFailure(e);
            return null;
        }
    }

    public boolean storeClose(int id) {
        StorePage page = storePage(id);
        if (page == null) return false;
        synchronized (storePages) {
            storePages.remove(id);
        }
        if (page.connection != null) page.connection.disconnect();
        return true;
    }

    private static String storeFailure(Exception e) {
        if (e instanceof SSLException)
            return "The connection to the site is not safe: its certificate was not accepted. Is this device's date right?";
        if (e instanceof SocketTimeoutException) return "The site stopped answering.";
        if (e instanceof UnknownHostException || e instanceof ConnectException) return "The site cannot be reached. Is this device online?";
        return "The connection was lost.";
    }
}
