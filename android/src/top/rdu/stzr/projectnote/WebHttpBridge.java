package top.rdu.stzr.projectnote;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Iterator;

public final class WebHttpBridge {
    private static final int MAX_RESPONSE_BYTES = 16 * 1024 * 1024;

    public static final class HttpResult {
        public int statusCode = 0;
        public String error = "";
        public byte[] body = new byte[0];
    }

    private WebHttpBridge() {}

    public static HttpResult request(String urlStr,
                                     String method,
                                     String headersJson,
                                     byte[] requestBody,
                                     int timeoutMs) {
        HttpResult res = new HttpResult();
        HttpURLConnection conn = null;
        try {
            URL url = new URL(urlStr);
            String proto = url.getProtocol() == null ? "" : url.getProtocol().toLowerCase();
            if (!"https".equals(proto) && !"http".equals(proto)) {
                res.error = "Unsupported URL scheme: " + proto;
                return res;
            }

            conn = (HttpURLConnection) url.openConnection();
            conn.setInstanceFollowRedirects(false);
            conn.setConnectTimeout(Math.max(3000, Math.min(timeoutMs, 30000)));
            conn.setReadTimeout(Math.max(5000, Math.min(timeoutMs, 60000)));
            conn.setRequestMethod(method == null || method.isEmpty() ? "GET" : method);
            conn.setUseCaches(false);
            conn.setRequestProperty("Accept-Encoding", "identity");

            if (headersJson != null && !headersJson.isEmpty()) {
                JSONObject hdrs = new JSONObject(headersJson);
                Iterator<String> keys = hdrs.keys();
                while (keys.hasNext()) {
                    String k = keys.next();
                    String v = hdrs.optString(k, "");
                    if (k != null && !k.isEmpty() && !k.contains("\r") && !k.contains("\n")
                            && !v.contains("\r") && !v.contains("\n")) {
                        conn.setRequestProperty(k, v);
                    }
                }
            }

            if (requestBody != null && requestBody.length > 0 && !"GET".equalsIgnoreCase(conn.getRequestMethod())) {
                conn.setDoOutput(true);
                conn.setFixedLengthStreamingMode(requestBody.length);
                try (OutputStream os = conn.getOutputStream()) {
                    os.write(requestBody);
                }
            }

            res.statusCode = conn.getResponseCode();
            InputStream stream = (res.statusCode >= 200 && res.statusCode < 400)
                    ? conn.getInputStream()
                    : conn.getErrorStream();

            if (stream != null) {
                try (InputStream in = stream; ByteArrayOutputStream out = new ByteArrayOutputStream()) {
                    byte[] buf = new byte[16384];
                    int total = 0;
                    int n;
                    while ((n = in.read(buf)) != -1) {
                        total += n;
                        if (total > MAX_RESPONSE_BYTES) {
                            res.error = "Response exceeded max allowed size";
                            res.body = new byte[0];
                            return res;
                        }
                        out.write(buf, 0, n);
                    }
                    res.body = out.toByteArray();
                }
            }
        } catch (Throwable t) {
            String msg = t.getMessage();
            res.error = (msg != null && !msg.isEmpty()) ? msg : t.getClass().getSimpleName();
        } finally {
            if (conn != null) {
                conn.disconnect();
            }
        }
        return res;
    }
}
