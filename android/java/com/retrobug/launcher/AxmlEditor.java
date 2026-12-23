// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Reads and edits a compiled (binary, "AXML") AndroidManifest.xml.
//
// Why this exists: the repackager has to make a 32-bit game installable on a 64-bit-only phone, and the
// manifest is where the platform decides whether it will. Android 14+ refuses an APK whose targetSdkVersion
// is below 24, and old games ship with none at all (Gumball Lite: minSdkVersion only) or an old one (Angry
// Birds Go: 22). The phone has no aapt2, so the edit is done on the binary form directly.
//
// Why not a general AXML library: only a handful of reads and one write are needed, and the write has a
// structural catch — the resource map pairs attribute *names* with resource ids by position, so it indexes
// the first N pool strings. A new attribute name with an id therefore has to land at index N, which shifts
// every later string reference in every chunk. Doing that by hand over a minimal chunk model is smaller and
// easier to audit than carrying a dependency.
//
// Pure Java, no `android.*` import, so tools/run_java_tests.sh runs it on the PC against real aapt2 output.
// Chunk layouts follow frameworks/base/libs/androidfw/include/androidfw/ResourceTypes.h.
package com.retrobug.launcher;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

final class AxmlEditor {
    private static final int RES_XML_TYPE = 0x0003;
    private static final int RES_STRING_POOL_TYPE = 0x0001;
    private static final int RES_XML_RESOURCE_MAP_TYPE = 0x0180;
    private static final int XML_START_NAMESPACE = 0x0100;
    private static final int XML_END_NAMESPACE = 0x0101;
    private static final int XML_START_ELEMENT = 0x0102;
    private static final int XML_END_ELEMENT = 0x0103;
    private static final int XML_CDATA = 0x0104;

    private static final int POOL_UTF8_FLAG = 0x100;
    private static final int POOL_SORTED_FLAG = 0x1;
    private static final int TYPE_STRING = 0x03;
    private static final int TYPE_INT_DEC = 0x10;
    static final int TYPE_INT_BOOLEAN = 0x12;
    private static final int ATTR_SIZE = 20;
    private static final int NODE_HEADER = 16;

    private static final int ATTR_MIN_SDK_VERSION = 0x0101020c;
    private static final int ATTR_TARGET_SDK_VERSION = 0x01010270;
    private static final String ANDROID_NS = "http://schemas.android.com/apk/res/android";

    private final List<String> strings = new ArrayList<>();
    private boolean utf8;
    private int poolFlags;
    private byte[] poolBytes;           // the original pool chunk; reused verbatim until a string is added
    private boolean poolDirty;
    private int[] resIds;               // null: the file had no resource map
    private final List<byte[]> nodes = new ArrayList<>();

    private AxmlEditor() {}

    // ---- little-endian accessors over a byte[]; ByteBuffer would be heavier than the three widths needed.
    private static int u16(byte[] b, int o) { return (b[o] & 0xff) | (b[o + 1] & 0xff) << 8; }
    private static int s32(byte[] b, int o) {
        return (b[o] & 0xff) | (b[o + 1] & 0xff) << 8 | (b[o + 2] & 0xff) << 16 | (b[o + 3] & 0xff) << 24;
    }
    private static void put16(byte[] b, int o, int v) { b[o] = (byte) v; b[o + 1] = (byte) (v >> 8); }
    private static void put32(byte[] b, int o, int v) {
        b[o] = (byte) v; b[o + 1] = (byte) (v >> 8); b[o + 2] = (byte) (v >> 16); b[o + 3] = (byte) (v >> 24);
    }

    static AxmlEditor parse(byte[] axml) throws IOException {
        try {
            return parseChunks(axml);
        } catch (IndexOutOfBoundsException | NegativeArraySizeException ex) {
            // Chunk fields are untrusted offsets and lengths; the checks below catch the likely lies, and this
            // is the backstop so no input ever escapes as an unnamed runtime exception.
            throw new IOException("binary XML malformed: " + ex, ex);
        }
    }

    private static AxmlEditor parseChunks(byte[] axml) throws IOException {
        if (axml.length < 8 || u16(axml, 0) != RES_XML_TYPE || u16(axml, 2) != 8 || s32(axml, 4) != axml.length) {
            throw new IOException("not a binary XML manifest (file header is not a RES_XML chunk covering the file)");
        }
        AxmlEditor e = new AxmlEditor();
        int pos = 8;
        while (pos < axml.length) {
            if (pos + 8 > axml.length) throw new IOException("binary XML truncated: chunk header at " + pos);
            int type = u16(axml, pos), size = s32(axml, pos + 4);
            if (size < 8 || size % 4 != 0 || pos + size > axml.length) {
                throw new IOException("binary XML chunk 0x" + Integer.toHexString(type) + " at " + pos
                        + " has bad size " + size);
            }
            byte[] chunk = new byte[size];
            System.arraycopy(axml, pos, chunk, 0, size);
            if (type == RES_STRING_POOL_TYPE) {
                e.readPool(chunk);
            } else if (type == RES_XML_RESOURCE_MAP_TYPE) {
                if (u16(chunk, 2) < 8 || u16(chunk, 2) > size) throw new IOException("resource map header size " + u16(chunk, 2) + " is outside its chunk");
                e.resIds = new int[(size - u16(chunk, 2)) / 4];
                for (int i = 0; i < e.resIds.length; i++) e.resIds[i] = s32(chunk, u16(chunk, 2) + i * 4);
            } else {
                checkNode(chunk, pos);
                e.nodes.add(chunk);
            }
            pos += size;
        }
        if (e.poolBytes == null) throw new IOException("binary XML has no string pool");
        return e;
    }

    /** Reject a node chunk too short for the fields the readers and shifters will touch in it. */
    private static void checkNode(byte[] c, int pos) throws IOException {
        int type = u16(c, 0), min;
        switch (type) {
            case XML_START_ELEMENT: min = NODE_HEADER + 20; break;
            case XML_START_NAMESPACE: case XML_END_NAMESPACE: case XML_END_ELEMENT: min = NODE_HEADER + 8; break;
            case XML_CDATA: min = NODE_HEADER + 12; break;
            default: min = 8;
        }
        if (c.length < min || (type >= XML_START_NAMESPACE && type <= XML_CDATA && u16(c, 2) != NODE_HEADER)) {
            throw new IOException("binary XML malformed: node 0x" + Integer.toHexString(type) + " at " + pos
                    + " is too short or has a bad header");
        }
        if (type == XML_START_ELEMENT) {
            long end = (long) NODE_HEADER + u16(c, NODE_HEADER + 8) + (long) attrCount(c) * u16(c, NODE_HEADER + 10);
            if (u16(c, NODE_HEADER + 10) < ATTR_SIZE || end > c.length) {
                throw new IOException("binary XML malformed: attributes of element at " + pos + " overrun the chunk");
            }
        }
    }

    // ---------------------------------------------------------------- string pool

    private void readPool(byte[] c) throws IOException {
        int hdr = u16(c, 2), count = s32(c, 8), styles = s32(c, 12), start = s32(c, 20);
        poolFlags = s32(c, 16);
        utf8 = (poolFlags & POOL_UTF8_FLAG) != 0;
        // Manifests carry no styled text; refusing beats silently dropping span data on the rewrite.
        if (styles != 0) throw new IOException("string pool has styles; not supported for a manifest");
        for (int i = 0; i < count; i++) {
            int p = start + s32(c, hdr + i * 4);
            if (p >= c.length) throw new IOException("string " + i + " offset " + p + " is outside the pool");
            strings.add(utf8 ? readUtf8(c, p) : readUtf16(c, p));
        }
        poolBytes = c;
    }

    private static String readUtf16(byte[] c, int p) {
        int len = u16(c, p);
        p += 2;
        if ((len & 0x8000) != 0) { len = ((len & 0x7fff) << 16) | u16(c, p); p += 2; }
        return new String(c, p, len * 2, StandardCharsets.UTF_16LE);
    }

    private static String readUtf8(byte[] c, int p) {
        int chars = c[p++] & 0xff;                       // UTF-16 length: skipped, only the byte length is needed
        if ((chars & 0x80) != 0) p++;
        int len = c[p++] & 0xff;
        if ((len & 0x80) != 0) len = ((len & 0x7f) << 8) | (c[p++] & 0xff);
        return new String(c, p, len, StandardCharsets.UTF_8);
    }

    private byte[] writePool() {
        ByteArrayOutputStream data = new ByteArrayOutputStream();
        int[] offs = new int[strings.size()];
        for (int i = 0; i < offs.length; i++) {
            offs[i] = data.size();
            String s = strings.get(i);
            if (utf8) {
                byte[] raw = s.getBytes(StandardCharsets.UTF_8);
                writeUtf8Len(data, s.length());
                writeUtf8Len(data, raw.length);
                data.write(raw, 0, raw.length);
                data.write(0);
            } else {
                int n = s.length();
                if (n > 0x7fff) { data.write((n >> 16) | 0x80); data.write(n >> 24); }
                data.write(n); data.write(n >> 8);
                byte[] raw = s.getBytes(StandardCharsets.UTF_16LE);
                data.write(raw, 0, raw.length);
                data.write(0); data.write(0);
            }
        }
        while (data.size() % 4 != 0) data.write(0);
        int hdr = 28, start = hdr + 4 * offs.length;
        byte[] out = new byte[start + data.size()];
        put16(out, 0, RES_STRING_POOL_TYPE);
        put16(out, 2, hdr);
        put32(out, 4, out.length);
        put32(out, 8, offs.length);
        put32(out, 12, 0);
        // A sorted pool promises binary-searchable order; an inserted string breaks that, so the claim is dropped.
        put32(out, 16, poolFlags & ~POOL_SORTED_FLAG);
        put32(out, 20, start);
        put32(out, 24, 0);
        for (int i = 0; i < offs.length; i++) put32(out, hdr + 4 * i, offs[i]);
        System.arraycopy(data.toByteArray(), 0, out, start, data.size());
        return out;
    }

    private static void writeUtf8Len(ByteArrayOutputStream o, int n) {
        if (n > 0x7f) { o.write((n >> 8) | 0x80); o.write(n); } else o.write(n);
    }

    // ---------------------------------------------------------------- reading

    private String str(int i) { return i < 0 || i >= strings.size() ? null : strings.get(i); }

    private int indexOf(String s) { return strings.indexOf(s); }

    /** Offset of attribute {@code i} inside a START_ELEMENT chunk. */
    private static int attrOff(byte[] c, int i) { return NODE_HEADER + u16(c, NODE_HEADER + 8) + i * u16(c, NODE_HEADER + 10); }

    private static int attrCount(byte[] c) { return u16(c, NODE_HEADER + 12); }

    /** First START_ELEMENT named {@code name}, or -1. */
    private int findElement(String name) {
        for (int i = 0; i < nodes.size(); i++) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) == XML_START_ELEMENT && name.equals(str(s32(c, NODE_HEADER + 4)))) return i;
        }
        return -1;
    }

    /** Offset of the attribute named {@code attr} (any namespace is fine for a name unique per element), or -1. */
    private int findAttr(byte[] c, String attr) {
        for (int i = 0; i < attrCount(c); i++) {
            if (attr.equals(str(s32(c, attrOff(c, i) + 4)))) return attrOff(c, i);
        }
        return -1;
    }

    private Integer intAttr(String element, String attr) {
        int n = findElement(element);
        if (n < 0) return null;
        byte[] c = nodes.get(n);
        int a = findAttr(c, attr);
        return a < 0 ? null : s32(c, a + 16);
    }

    String packageName() {
        int n = findElement("manifest");
        if (n < 0) return null;
        byte[] c = nodes.get(n);
        int a = findAttr(c, "package");
        if (a < 0) return null;
        int raw = s32(c, a + 8);
        return raw >= 0 ? str(raw) : ((c[a + 15] & 0xff) == TYPE_STRING ? str(s32(c, a + 16)) : null);
    }

    Integer minSdk() { return usesSdk("minSdkVersion"); }

    Integer targetSdk() { return usesSdk("targetSdkVersion"); }

    /**
     * Reads the last explicit value in the source manifest. Some legacy games split the SDK attributes across
     * multiple elements. Normalize those elements before writing a copy for Android.
     */
    private Integer usesSdk(String attr) {
        Integer v = null;
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !"uses-sdk".equals(str(s32(c, NODE_HEADER + 4)))) continue;
            int a = findAttr(c, attr);
            if (a >= 0) v = s32(c, a + 16);
        }
        return v;
    }

    /** Attribute names of the first {@code element}, in file order (tests check the resource-id ordering). */
    /** Attribute names, in order, of the first {@code element} whose android:name is {@code name}. */
    List<String> attrNamesOf(String element, String name) {
        List<String> out = new ArrayList<>();
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !element.equals(str(s32(c, NODE_HEADER + 4)))) continue;
            if (!name.equals(stringValue(c, findAttr(c, "name")))) continue;
            for (int i = 0; i < attrCount(c); i++) out.add(str(s32(c, attrOff(c, i) + 4)));
            return out;
        }
        return out;
    }

    List<String> attrNames(String element) {
        List<String> out = new ArrayList<>();
        int n = findElement(element);
        if (n < 0) return out;
        byte[] c = nodes.get(n);
        for (int i = 0; i < attrCount(c); i++) out.add(str(s32(c, attrOff(c, i) + 4)));
        return out;
    }

    Boolean extractNativeLibs() {
        Integer v = intAttr("application", "extractNativeLibs");
        return v == null ? null : v != 0;
    }

    Boolean hasCode() {
        Integer v = intAttr("application", "hasCode");
        return v == null ? null : v != 0;
    }

    /** String value of attribute {@code attr} of the first {@code element} whose android:name is {@code name}. */
    String stringAttrOf(String element, String name, String attr) {
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !element.equals(str(s32(c, NODE_HEADER + 4)))) continue;
            if (!name.equals(stringValue(c, findAttr(c, "name")))) continue;
            return stringValue(c, findAttr(c, attr));
        }
        return null;
    }

    private String stringValue(byte[] c, int a) {
        if (a < 0) return null;
        int raw = s32(c, a + 8);
        return raw >= 0 ? str(raw) : ((c[a + 15] & 0xff) == TYPE_STRING ? str(s32(c, a + 16)) : null);
    }

    // ---------------------------------------------------------------- editing

    void setTargetSdk(int value) throws IOException { setUsesSdk("targetSdkVersion", ATTR_TARGET_SDK_VERSION, value); }

    void setMinSdk(int value) throws IOException { setUsesSdk("minSdkVersion", ATTR_MIN_SDK_VERSION, value); }

    /** Consolidates split SDK declarations so a later element cannot reset values to Android's defaults. */
    boolean mergeUsesSdk() throws IOException {
        int first = findElement("uses-sdk");
        if (first < 0) return false;
        List<Integer> duplicates = new ArrayList<>();
        for (int i = first + 1; i < nodes.size(); i++) {
            byte[] node = nodes.get(i);
            if (u16(node, 0) == XML_START_ELEMENT && "uses-sdk".equals(str(s32(node, NODE_HEADER + 4)))) {
                duplicates.add(i);
            }
        }
        if (duplicates.isEmpty()) return false;
        Map<String, byte[]> attributes = new LinkedHashMap<>();
        List<Integer> declarations = new ArrayList<>(duplicates.size() + 1);
        declarations.add(first);
        declarations.addAll(duplicates);
        for (int index : declarations) {
            byte[] node = nodes.get(index);
            if (index + 1 >= nodes.size() || u16(nodes.get(index + 1), 0) != XML_END_ELEMENT
                    || !"uses-sdk".equals(str(s32(nodes.get(index + 1), NODE_HEADER + 4)))
                    || u16(node, NODE_HEADER + 10) != ATTR_SIZE) {
                throw new IOException("unsupported <uses-sdk> structure");
            }
            for (int i = 0; i < attrCount(node); i++) {
                int offset = attrOff(node, i);
                String key = str(s32(node, offset)) + "\n" + str(s32(node, offset + 4));
                attributes.put(key, Arrays.copyOfRange(node, offset, offset + ATTR_SIZE));
            }
        }
        List<byte[]> sorted = new ArrayList<>(attributes.values());
        sorted.sort(new Comparator<byte[]>() {
            @Override public int compare(byte[] left, byte[] right) {
                return Integer.compare(resourceId(left), resourceId(right));
            }

            private int resourceId(byte[] attribute) {
                int name = s32(attribute, 4);
                if (resIds == null || name < 0 || name >= resIds.length || resIds[name] == 0) {
                    return Integer.MAX_VALUE;
                }
                return resIds[name];
            }
        });
        byte[] original = nodes.get(first);
        byte[] merged = element(XML_START_ELEMENT, s32(original, 8), s32(original, NODE_HEADER + 4), sorted.size());
        for (int i = 0; i < sorted.size(); i++) {
            System.arraycopy(sorted.get(i), 0, merged, attrOff(merged, i), ATTR_SIZE);
        }
        for (int i = duplicates.size() - 1; i >= 0; i--) {
            int offset = duplicates.get(i);
            nodes.subList(offset, offset + 2).clear();
        }
        nodes.set(first, merged);
        return true;
    }

    /** Sets an int attribute of {@code <uses-sdk>}: rewritten in place, inserted, or with a new element. */
    private void setUsesSdk(String attr, int resId, int value) throws IOException {
        int us = findElement("uses-sdk");
        if (us >= 0) {
            int a = findAttr(nodes.get(us), attr);
            if (a >= 0) {                       // already there: rewrite the typed value, nothing else moves
                byte[] c = nodes.get(us);
                putTyped(c, a, value);
                return;
            }
        }
        int manifest = findElement("manifest");
        if (manifest < 0) throw new IOException("manifest has no <manifest> element");
        int nameIdx = ensureAttrName(attr, resId);
        int androidNs = indexOf(ANDROID_NS);
        if (androidNs < 0) throw new IOException("manifest declares no android namespace to attach " + attr + " to");
        if (us >= 0) {
            nodes.set(us, withAttribute(nodes.get(us), androidNs, nameIdx, resId, value));
            return;
        }
        // No <uses-sdk> at all: give <manifest> one as its first child.
        int tag = strings.indexOf("uses-sdk");
        if (tag < 0) { strings.add("uses-sdk"); tag = strings.size() - 1; poolDirty = true; }
        int line = s32(nodes.get(manifest), 8);
        byte[] start = new byte[NODE_HEADER + 20];
        put16(start, 0, XML_START_ELEMENT); put16(start, 2, NODE_HEADER); put32(start, 4, start.length);
        put32(start, 8, line); put32(start, 12, -1);
        put32(start, NODE_HEADER, -1); put32(start, NODE_HEADER + 4, tag);
        put16(start, NODE_HEADER + 8, 20); put16(start, NODE_HEADER + 10, ATTR_SIZE);
        byte[] end = new byte[NODE_HEADER + 8];
        put16(end, 0, XML_END_ELEMENT); put16(end, 2, NODE_HEADER); put32(end, 4, end.length);
        put32(end, 8, line); put32(end, 12, -1);
        put32(end, NODE_HEADER, -1); put32(end, NODE_HEADER + 4, tag);
        nodes.add(manifest + 1, end);
        nodes.add(manifest + 1, withAttribute(start, androidNs, nameIdx, resId, value));
    }

    /**
     * Targeting API 31+ requires an explicit {@code android:exported} on every activity, activity-alias, service and
     * receiver that has an intent filter; before 31 such a component was exported by default. This writes that old
     * default, {@code exported="true"}, onto each one that lacks the attribute, so raising the target does not change
     * which components other apps can reach (and the platform does not refuse the install). Returns how many.
     */
    int setExportedDefaults() throws IOException {
        final java.util.Set<String> kinds = new java.util.HashSet<>(
                java.util.Arrays.asList("activity", "activity-alias", "service", "receiver"));
        int changed = 0;
        java.util.ArrayDeque<Integer> open = new java.util.ArrayDeque<>();
        java.util.Set<Integer> needs = new java.util.LinkedHashSet<>();
        for (int i = 0; i < nodes.size(); i++) {
            byte[] c = nodes.get(i);
            int type = u16(c, 0);
            if (type == XML_START_ELEMENT) {
                String name = str(s32(c, NODE_HEADER + 4));
                if (name.equals("intent-filter") && !open.isEmpty()) {
                    int parent = open.peek();
                    byte[] p = nodes.get(parent);
                    if (kinds.contains(str(s32(p, NODE_HEADER + 4))) && findAttr(p, "exported") < 0) needs.add(parent);
                }
                open.push(i);
            } else if (type == XML_END_ELEMENT && !open.isEmpty()) {
                open.pop();
            }
        }
        if (needs.isEmpty()) return 0;
        int nameIdx = ensureAttrName("exported", ATTR_EXPORTED);  // first: it may insert into the pool
        int androidNs = indexOf(ANDROID_NS);
        if (androidNs < 0) throw new IOException("manifest declares no android namespace");
        for (int idx : needs) {
            byte[] c = withAttribute(nodes.get(idx), androidNs, nameIdx, ATTR_EXPORTED, -1);
            int off = findAttr(c, "exported");
            c[off + 15] = TYPE_INT_BOOLEAN;
            put32(c, off + 16, -1);
            put32(c, off + 8, -1);
            nodes.set(idx, c);
            changed++;
        }
        return changed;
    }

    private static final int ATTR_DEBUGGABLE = 0x0101000f;
    private static final int ATTR_APP_CATEGORY = 0x01010545;
    private static final int ATTR_USES_CLEARTEXT = 0x010104ec;

    /**
     * Sets {@code <application android:usesCleartextTraffic="true">}: the default until target 28. False when the game
     * says something about it itself (that attribute or a network security config), which then stands.
     */
    boolean allowCleartext() throws IOException {
        int app = findElement("application");
        if (app < 0) return false;
        if (findAttr(nodes.get(app), "usesCleartextTraffic") >= 0 || findAttr(nodes.get(app), "networkSecurityConfig") >= 0) {
            return false;
        }
        int nameIdx = ensureAttrName("usesCleartextTraffic", ATTR_USES_CLEARTEXT);  // first: it may insert into the pool
        int androidNs = indexOf(ANDROID_NS);
        if (androidNs < 0) return false;
        app = findElement("application");
        byte[] c = withAttribute(nodes.get(app), androidNs, nameIdx, ATTR_USES_CLEARTEXT, -1);
        int off = findAttr(c, "usesCleartextTraffic");
        c[off + 15] = TYPE_INT_BOOLEAN;
        put32(c, off + 16, -1);
        put32(c, off + 8, -1);  // no raw string value
        nodes.set(app, c);
        return true;
    }

    /** Preserve an explicitly declared legacy game classification on modern Android. */
    boolean promoteLegacyGameCategory() throws IOException {
        int app = findElement("application");
        if (app < 0) return false;
        byte[] c = nodes.get(app);
        if (findAttr(c, "appCategory") >= 0) return false;
        int legacy = findAttr(c, "isGame");
        if (legacy < 0 || !ANDROID_NS.equals(str(s32(c, legacy)))
                || c[legacy + 15] != TYPE_INT_BOOLEAN || s32(c, legacy + 16) == 0) return false;
        int nameIdx = ensureAttrName("appCategory", ATTR_APP_CATEGORY);
        // ApplicationInfo.CATEGORY_GAME is the enum value 0.
        nodes.set(app, withAttribute(nodes.get(app), indexOf(ANDROID_NS), nameIdx, ATTR_APP_CATEGORY, 0));
        return true;
    }

    /**
     * Sets {@code <application android:debuggable="true">} — a diagnostics option (profiling with simpleperf,
     * {@code run-as} for the app's files), never a default: a debuggable app is slower and exposes its data.
     */
    void setDebuggable() throws IOException {
        int app = findElement("application");
        if (app < 0) throw new IOException("manifest has no <application> element");
        byte[] c = nodes.get(app);
        int off = findAttr(c, "debuggable");
        if (off < 0) {
            int nameIdx = ensureAttrName("debuggable", ATTR_DEBUGGABLE);  // first: it may insert into the pool
            int androidNs = indexOf(ANDROID_NS);
            if (androidNs < 0) throw new IOException("manifest declares no android namespace");
            c = withAttribute(nodes.get(findElement("application")), androidNs, nameIdx, ATTR_DEBUGGABLE, -1);
            nodes.set(app, c);
            off = findAttr(c, "debuggable");
        }
        c[off + 15] = TYPE_INT_BOOLEAN;
        put32(c, off + 16, -1);
        put32(c, off + 8, -1);  // no raw string value
    }

    /**
     * Adds {@code <queries><provider android:authorities=authority/></queries>} as a child of {@code <manifest>},
     * before {@code <application>}: from API 30 an app sees another app's provider only when it declares it. False
     * when that provider is already declared under a {@code <queries>}.
     */
    boolean addQueriesProvider(String authority) throws IOException {
        boolean inQueries = false;
        for (byte[] c : nodes) {
            int type = u16(c, 0);
            if (type != XML_START_ELEMENT && type != XML_END_ELEMENT) continue;
            String el = str(s32(c, NODE_HEADER + 4));
            if ("queries".equals(el)) inQueries = type == XML_START_ELEMENT;
            if (inQueries && type == XML_START_ELEMENT && "provider".equals(el)
                    && authority.equals(stringValue(c, findAttr(c, "authorities")))) {
                return false;
            }
        }
        int app = findElement("application");
        if (app < 0) throw new IOException("manifest has no <application> element");
        int nAuth = ensureAttrName("authorities", ATTR_AUTHORITIES);  // first: it may insert into the pool
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace");
        int tQueries = poolString("queries"), tProvider = poolString("provider"), vAuth = poolString(authority);
        app = findElement("application");
        int line = s32(nodes.get(app), 8);
        byte[] qStart = element(XML_START_ELEMENT, line, tQueries, 0);
        byte[] pStart = element(XML_START_ELEMENT, line, tProvider, 1);
        putStringAttr(pStart, NODE_HEADER + 20, ns, nAuth, vAuth);
        byte[] pEnd = element(XML_END_ELEMENT, line, tProvider, 0);
        byte[] qEnd = element(XML_END_ELEMENT, line, tQueries, 0);
        nodes.add(app, qEnd);
        nodes.add(app, pEnd);
        nodes.add(app, pStart);
        nodes.add(app, qStart);
        return true;
    }

    /** A start (with room for `attrs` attributes) or end element node for tag pool index `tag`. */
    private static byte[] element(int type, int line, int tag, int attrs) {
        boolean start = type == XML_START_ELEMENT;
        byte[] n = new byte[NODE_HEADER + (start ? 20 + attrs * ATTR_SIZE : 8)];
        put16(n, 0, type); put16(n, 2, NODE_HEADER); put32(n, 4, n.length);
        put32(n, 8, line); put32(n, 12, -1);
        put32(n, NODE_HEADER, -1); put32(n, NODE_HEADER + 4, tag);
        if (start) {
            put16(n, NODE_HEADER + 8, 20); put16(n, NODE_HEADER + 10, ATTR_SIZE);
            put16(n, NODE_HEADER + 12, attrs);
        }
        return n;
    }

    private static final int ATTR_VERSION_NAME = 0x0101021c;

    /** {@code <manifest android:versionName>}, or null when absent or not a string. */
    String versionName() {
        int m = findElement("manifest");
        if (m < 0) return null;
        byte[] c = nodes.get(m);
        return stringValue(c, findAttr(c, "versionName"));
    }

    /** Sets {@code <manifest android:versionName>} (added when absent). */
    void setVersionName(String value) throws IOException {
        int m = findElement("manifest");
        if (m < 0) throw new IOException("manifest has no <manifest> element");
        byte[] c = nodes.get(m);
        int off = findAttr(c, "versionName");
        if (off < 0) {
            int nameIdx = ensureAttrName("versionName", ATTR_VERSION_NAME);  // first: it may insert into the pool
            int androidNs = indexOf(ANDROID_NS);
            if (androidNs < 0) throw new IOException("manifest declares no android namespace");
            c = withAttribute(nodes.get(findElement("manifest")), androidNs, nameIdx, ATTR_VERSION_NAME, 0);
            nodes.set(m, c);
            off = findAttr(c, "versionName");
        }
        int idx = poolString(value);  // appended at the end: no index shifts
        put32(c, off + 8, idx);
        put16(c, off + 12, 8);
        c[off + 14] = 0;
        c[off + 15] = TYPE_STRING;
        put32(c, off + 16, idx);
    }

    private static final int ATTR_NAME = 0x01010003;
    private static final int ATTR_EXPORTED = 0x01010010;
    private static final int ATTR_AUTHORITIES = 0x01010018;
    private static final int ATTR_INIT_ORDER = 0x0101001a;
    private static final int ATTR_REQUIRED = 0x0101028e;

    /**
     * Adds {@code <provider android:name=cls android:exported="false" android:authorities=auth
     * android:initOrder=initOrder/>} as the last child of {@code <application>}. The targetSdk shims run from
     * that provider: the platform creates providers before Application.onCreate and before any activity or
     * service, and a high initOrder puts it ahead of the game's own providers.
     */
    void addProvider(String cls, String authorities, int initOrder) throws IOException {
        addProvider(cls, authorities, initOrder, false);
    }

    /** As {@link #addProvider(String, String, int)}, with android:exported set to `exported`. */
    void addProvider(String cls, String authorities, int initOrder, boolean exported) throws IOException {
        int app = findElement("application");
        if (app < 0) throw new IOException("manifest has no <application> element");
        // Names first: each insert shifts later pool indexes, so no index is taken until they are all in.
        int nName = ensureAttrName("name", ATTR_NAME);
        int nExported = ensureAttrName("exported", ATTR_EXPORTED);
        int nAuth = ensureAttrName("authorities", ATTR_AUTHORITIES);
        int nInit = ensureAttrName("initOrder", ATTR_INIT_ORDER);
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace to attach the provider to");
        int tag = poolString("provider"), vName = poolString(cls), vAuth = poolString(authorities);
        int end = -1;
        for (int i = nodes.size() - 1; i > app && end < 0; i--) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) == XML_END_ELEMENT && "application".equals(str(s32(c, NODE_HEADER + 4)))) end = i;
        }
        if (end < 0) throw new IOException("<application> has no end element");
        int line = s32(nodes.get(end), 8);
        // Attributes in resource-id order, as aapt2 writes them: name < exported < authorities < initOrder.
        byte[] start = new byte[NODE_HEADER + 20 + 4 * ATTR_SIZE];
        put16(start, 0, XML_START_ELEMENT); put16(start, 2, NODE_HEADER); put32(start, 4, start.length);
        put32(start, 8, line); put32(start, 12, -1);
        put32(start, NODE_HEADER, -1); put32(start, NODE_HEADER + 4, tag);
        put16(start, NODE_HEADER + 8, 20); put16(start, NODE_HEADER + 10, ATTR_SIZE);
        put16(start, NODE_HEADER + 12, 4);
        int a = NODE_HEADER + 20;
        putStringAttr(start, a, ns, nName, vName);
        put32(start, a + ATTR_SIZE, ns); put32(start, a + ATTR_SIZE + 4, nExported);
        put32(start, a + ATTR_SIZE + 8, -1); put16(start, a + ATTR_SIZE + 12, 8);
        start[a + ATTR_SIZE + 15] = TYPE_INT_BOOLEAN; put32(start, a + ATTR_SIZE + 16, exported ? -1 : 0);
        putStringAttr(start, a + 2 * ATTR_SIZE, ns, nAuth, vAuth);
        put32(start, a + 3 * ATTR_SIZE, ns); put32(start, a + 3 * ATTR_SIZE + 4, nInit);
        putTyped(start, a + 3 * ATTR_SIZE, initOrder);
        byte[] close = new byte[NODE_HEADER + 8];
        put16(close, 0, XML_END_ELEMENT); put16(close, 2, NODE_HEADER); put32(close, 4, close.length);
        put32(close, 8, line); put32(close, 12, -1);
        put32(close, NODE_HEADER, -1); put32(close, NODE_HEADER + 4, tag);
        nodes.add(end, close);
        nodes.add(end, start);
    }

    /**
     * Adds {@code <uses-library android:name=library android:required=required/>} as the last child of
     * {@code <application>}, unless the manifest already declares that library. False when nothing was added.
     * API 28 took org.apache.http.legacy off the default classpath; an app built before it that uses the Apache client
     * declares the library to get it back (developer.android.com, "Apache HTTP client deprecation").
     */
    boolean addUsesLibrary(String library, boolean required) throws IOException {
        if (stringAttrOf("uses-library", library, "name") != null) return false;
        int app = findElement("application");
        if (app < 0) throw new IOException("manifest has no <application> element");
        int nName = ensureAttrName("name", ATTR_NAME);
        int nRequired = ensureAttrName("required", ATTR_REQUIRED);
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace to attach the library to");
        int tag = poolString("uses-library"), vName = poolString(library);
        int end = -1;
        for (int i = nodes.size() - 1; i > app && end < 0; i--) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) == XML_END_ELEMENT && "application".equals(str(s32(c, NODE_HEADER + 4)))) end = i;
        }
        if (end < 0) throw new IOException("<application> has no end element");
        int line = s32(nodes.get(end), 8);
        // Attributes in resource-id order: name (0x01010003) < required (0x0101028e).
        byte[] start = new byte[NODE_HEADER + 20 + 2 * ATTR_SIZE];
        put16(start, 0, XML_START_ELEMENT); put16(start, 2, NODE_HEADER); put32(start, 4, start.length);
        put32(start, 8, line); put32(start, 12, -1);
        put32(start, NODE_HEADER, -1); put32(start, NODE_HEADER + 4, tag);
        put16(start, NODE_HEADER + 8, 20); put16(start, NODE_HEADER + 10, ATTR_SIZE);
        put16(start, NODE_HEADER + 12, 2);
        int a = NODE_HEADER + 20;
        putStringAttr(start, a, ns, nName, vName);
        put32(start, a + ATTR_SIZE, ns); put32(start, a + ATTR_SIZE + 4, nRequired);
        put32(start, a + ATTR_SIZE + 8, -1); put16(start, a + ATTR_SIZE + 12, 8);
        start[a + ATTR_SIZE + 15] = TYPE_INT_BOOLEAN; put32(start, a + ATTR_SIZE + 16, required ? -1 : 0);
        byte[] close = new byte[NODE_HEADER + 8];
        put16(close, 0, XML_END_ELEMENT); put16(close, 2, NODE_HEADER); put32(close, 4, close.length);
        put32(close, 8, line); put32(close, 12, -1);
        put32(close, NODE_HEADER, -1); put32(close, NODE_HEADER + 4, tag);
        nodes.add(end, close);
        nodes.add(end, start);
        return true;
    }

    private static final int ATTR_TARGET_ACTIVITY = 0x01010202;

    /**
     * After a rename, games still build activity class names from getPackageName() ("<new>.installer.GameInstaller"
     * for a class that is really "<old>.installer.GameInstaller"), and the start fails. Declares an activity-alias
     * under the new package for every activity whose class is under the old one. Returns how many were added.
     */
    int addRenamedActivityAliases(String oldPkg, String newPkg) throws IOException {
        List<String> targets = new ArrayList<>();
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !"activity".equals(str(s32(c, NODE_HEADER + 4)))) continue;
            String n = stringValue(c, findAttr(c, "name"));
            if (n == null) continue;
            String full = fullClassName(oldPkg, n);
            if (full.startsWith(oldPkg + ".") && !full.startsWith(newPkg + ".")) targets.add(full);
        }
        if (targets.isEmpty()) return 0;
        int nName = ensureAttrName("name", ATTR_NAME);
        int nTarget = ensureAttrName("targetActivity", ATTR_TARGET_ACTIVITY);
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace to attach the alias to");
        int tag = poolString("activity-alias");
        int end = -1;
        for (int i = nodes.size() - 1; i >= 0 && end < 0; i--) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) == XML_END_ELEMENT && "application".equals(str(s32(c, NODE_HEADER + 4)))) end = i;
        }
        if (end < 0) throw new IOException("<application> has no end element");
        int line = s32(nodes.get(end), 8);
        for (String full : targets) {
            int vName = poolString(newPkg + full.substring(oldPkg.length())), vTarget = poolString(full);
            byte[] start = new byte[NODE_HEADER + 20 + 2 * ATTR_SIZE];
            put16(start, 0, XML_START_ELEMENT); put16(start, 2, NODE_HEADER); put32(start, 4, start.length);
            put32(start, 8, line); put32(start, 12, -1);
            put32(start, NODE_HEADER, -1); put32(start, NODE_HEADER + 4, tag);
            put16(start, NODE_HEADER + 8, 20); put16(start, NODE_HEADER + 10, ATTR_SIZE);
            put16(start, NODE_HEADER + 12, 2);
            putStringAttr(start, NODE_HEADER + 20, ns, nName, vName);
            putStringAttr(start, NODE_HEADER + 20 + ATTR_SIZE, ns, nTarget, vTarget);
            byte[] close = new byte[NODE_HEADER + 8];
            put16(close, 0, XML_END_ELEMENT); put16(close, 2, NODE_HEADER); put32(close, 4, close.length);
            put32(close, 8, line); put32(close, 12, -1);
            put32(close, NODE_HEADER, -1); put32(close, NODE_HEADER + 4, tag);
            nodes.add(end++, start);
            nodes.add(end++, close);
        }
        return targets.size();
    }

    private static final int ATTR_VALUE = 0x01010024;

    /** The integer android:value of {@code <meta-data android:name=name>} under {@code <application>}, or null. */
    Integer metaDataInt(String name) {
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !"meta-data".equals(str(s32(c, NODE_HEADER + 4)))) continue;
            if (!name.equals(stringValue(c, findAttr(c, "name")))) continue;
            int a = findAttr(c, "value");
            return a < 0 || (c[a + 15] & 0xff) != TYPE_INT_DEC ? null : s32(c, a + 16);
        }
        return null;
    }

    /**
     * Adds {@code <meta-data android:name=name android:value=value/>} (an integer) as the last child of
     * {@code <application>}; PackageManager hands it back in ApplicationInfo.metaData (GET_META_DATA).
     */
    void addMetaDataInt(String name, int value) throws IOException { addMetaData(findElement("application"), name, value, null); }

    /** As {@link #addMetaDataInt}, with a string android:value. */
    void addMetaDataString(String name, String value) throws IOException {
        addMetaData(findElement("application"), name, 0, value);
    }

    Integer versionCode() { return intAttr("manifest", "versionCode"); }

    /** Supplies a default only when the provider has no explicit setting. */
    boolean addProviderMetaDataInt(String className, String name, int value) throws IOException {
        int provider = -1;
        for (int i = 0; i < nodes.size(); i++) {
            byte[] node = nodes.get(i);
            if (u16(node, 0) == XML_START_ELEMENT && "provider".equals(str(s32(node, NODE_HEADER + 4)))
                    && className.equals(stringValue(node, findAttr(node, "name")))) {
                provider = i;
                break;
            }
        }
        if (provider < 0) return false;
        for (int i = provider + 1; i < nodes.size(); i++) {
            byte[] node = nodes.get(i);
            int type = u16(node, 0);
            if (type != XML_START_ELEMENT && type != XML_END_ELEMENT) continue;
            String tag = str(s32(node, NODE_HEADER + 4));
            if (type == XML_END_ELEMENT && "provider".equals(tag)) break;
            if (type == XML_START_ELEMENT && "meta-data".equals(tag)
                    && name.equals(stringValue(node, findAttr(node, "name")))) return false;
        }
        addMetaData(provider, name, value, null);
        return true;
    }

    /** The string android:value of {@code <meta-data android:name=name>}, or null. */
    String metaDataString(String name) {
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !"meta-data".equals(str(s32(c, NODE_HEADER + 4)))) continue;
            if (!name.equals(stringValue(c, findAttr(c, "name")))) continue;
            return stringValue(c, findAttr(c, "value"));
        }
        return null;
    }

    private void addMetaData(int parent, String name, int intValue, String strValue) throws IOException {
        if (parent < 0) throw new IOException("manifest has no <application> element");
        int nName = ensureAttrName("name", ATTR_NAME);
        int nValue = ensureAttrName("value", ATTR_VALUE);
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace to attach the meta-data to");
        int tag = poolString("meta-data"), vName = poolString(name), vStr = strValue == null ? -1 : poolString(strValue);
        int end = parent + 1;
        int depth = 1;
        while (end < nodes.size()) {
            int type = u16(nodes.get(end), 0);
            if (type == XML_START_ELEMENT) depth++;
            if (type == XML_END_ELEMENT && --depth == 0) break;
            end++;
        }
        if (end == nodes.size()) throw new IOException("metadata parent has no end element");
        int line = s32(nodes.get(end), 8);
        // Attributes in resource-id order: name (0x01010003) < value (0x01010024).
        byte[] start = new byte[NODE_HEADER + 20 + 2 * ATTR_SIZE];
        put16(start, 0, XML_START_ELEMENT); put16(start, 2, NODE_HEADER); put32(start, 4, start.length);
        put32(start, 8, line); put32(start, 12, -1);
        put32(start, NODE_HEADER, -1); put32(start, NODE_HEADER + 4, tag);
        put16(start, NODE_HEADER + 8, 20); put16(start, NODE_HEADER + 10, ATTR_SIZE);
        put16(start, NODE_HEADER + 12, 2);
        int a = NODE_HEADER + 20;
        putStringAttr(start, a, ns, nName, vName);
        if (strValue != null) {
            putStringAttr(start, a + ATTR_SIZE, ns, nValue, vStr);
        } else {
            put32(start, a + ATTR_SIZE, ns); put32(start, a + ATTR_SIZE + 4, nValue);
            putTyped(start, a + ATTR_SIZE, intValue);
        }
        byte[] close = new byte[NODE_HEADER + 8];
        put16(close, 0, XML_END_ELEMENT); put16(close, 2, NODE_HEADER); put32(close, 4, close.length);
        put32(close, 8, line); put32(close, 12, -1);
        put32(close, NODE_HEADER, -1); put32(close, NODE_HEADER + 4, tag);
        nodes.add(end, close);
        nodes.add(end, start);
    }

    // ---------------------------------------------------------------- package rename

    /** Attributes holding a class name, by element; a relative one resolves against the manifest package. */
    private static final String[][] CLASS_ATTRS = {
            {"application", "name", "backupAgent", "manageSpaceActivity"},
            {"activity", "name", "parentActivityName"},
            {"activity-alias", "name", "targetActivity"},
            {"service", "name"}, {"receiver", "name"}, {"provider", "name"}, {"instrumentation", "name"},
    };
    private static final String[] PERMISSION_DECLS = {"permission", "permission-tree", "permission-group"};
    private static final String[] PERMISSION_REFS = {"name", "permission", "readPermission", "writePermission", "permissionGroup"};

    private static boolean in(String s, String... set) {
        for (String x : set) if (x.equals(s)) return true;
        return false;
    }

    private static boolean isClassAttr(String element, String attr) {
        for (String[] row : CLASS_ATTRS) {
            if (!row[0].equals(element)) continue;
            for (int i = 1; i < row.length; i++) if (row[i].equals(attr)) return true;
        }
        return false;
    }

    /** {@code name} as the platform resolves it against package {@code pkg} (PackageParser.buildClassName). */
    static String fullClassName(String pkg, String name) {
        if (name.startsWith(".")) return pkg + name;
        return name.indexOf('.') < 0 ? pkg + "." + name : name;
    }

    /**
     * {@code v} (an authority or a declared permission) moved from {@code old} to {@code neu}: a name under the old
     * package keeps its tail; any other gets the new package's tail (or the whole new package) appended, because
     * the platform refuses a second app declaring the same authority or permission whatever its prefix.
     */
    static String renamedName(String old, String neu, String v) {
        if (v.equals(old) || v.startsWith(old + ".")) return neu + v.substring(old.length());
        return v + (neu.startsWith(old + ".") ? neu.substring(old.length()) : "." + neu);
    }

    /**
     * The provider authorities the manifest declares. A DEX that names one of them as a string (a game opening its
     * own provider, e.g. Rolling Sky's ServicePreferencesHelper) can only follow a rename that fits the bytes the
     * string table already holds, so the repack must know them before it renames.
     */
    List<String> providerAuthorities() {
        List<String> out = new ArrayList<>();
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !"provider".equals(str(s32(c, NODE_HEADER + 4)))) continue;
            String v = stringValue(c, findAttr(c, "authorities"));
            if (v == null) continue;
            for (String a : v.split(";", -1)) if (!a.isEmpty()) out.add(a);
        }
        return out;
    }

    /** Authority renames to use instead of the generic rule (a name that fits a DEX string, see providerAuthorities). */
    void setAuthorityOverrides(java.util.Map<String, String> overrides) {
        authorityOverrides.clear();
        if (overrides != null) authorityOverrides.putAll(overrides);
    }

    /** Every authority the last {@link #renamePackage} renamed, as old -> new. */
    java.util.Map<String, String> authorityRenames() {
        return new java.util.LinkedHashMap<>(authorityRenames);
    }

    private final java.util.Map<String, String> authorityOverrides = new java.util.LinkedHashMap<>();
    private final java.util.Map<String, String> authorityRenames = new java.util.LinkedHashMap<>();

    private static final java.util.regex.Pattern PACKAGE_NAME =
            java.util.regex.Pattern.compile("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+");

    /**
     * Renames the manifest package to {@code neu} so the app installs beside the original. The DEX keeps its
     * classes, so every class name the manifest gives relative to the old package (".Main", "Main") is written
     * out in full against the old package first; provider authorities and declared permissions are renamed
     * (they must be unique on the device), with every reference to a renamed permission; an intent-filter
     * category equal to the old package (GCM/C2DM) and taskAffinity/process names under it follow the package.
     * Returns one report line per change.
     */
    List<String> renamePackage(String neu) throws IOException {
        return renamePackage(neu, null);
    }

    /** A provider can use both a DEX literal and an authority built from the current package name. */
    List<String> renamePackage(String neu, String packageDerivedAuthority) throws IOException {
        String old = packageName();
        if (old == null) throw new IOException("manifest has no package to rename");
        if (!PACKAGE_NAME.matcher(neu).matches()) throw new IOException("not a valid package name: " + neu);
        if (neu.equals(old)) throw new IOException("new package is the same as the old one: " + neu);
        List<String> out = new ArrayList<>();
        java.util.Map<String, String> perms = new java.util.LinkedHashMap<>();
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT || !in(str(s32(c, NODE_HEADER + 4)), PERMISSION_DECLS)) continue;
            String v = stringValue(c, findAttr(c, "name"));
            if (v != null) perms.put(v, renamedName(old, neu, v));
        }
        boolean renamed = false;
        for (byte[] c : nodes) {
            if (u16(c, 0) != XML_START_ELEMENT) continue;
            String el = str(s32(c, NODE_HEADER + 4));
            for (int i = 0; i < attrCount(c); i++) {
                int a = attrOff(c, i);
                String attr = str(s32(c, a + 4)), v = stringValue(c, a);
                if (attr == null || v == null) continue;
                String nv = null;
                if ("manifest".equals(el) && "package".equals(attr)) {
                    nv = neu;
                    renamed = true;
                } else if (isClassAttr(el, attr) && !v.isEmpty()) {
                    nv = fullClassName(old, v);
                } else if ("meta-data".equals(el) && "value".equals(attr) && v.startsWith(".")
                        && "android.support.PARENT_ACTIVITY".equals(stringValue(c, findAttr(c, "name")))) {
                    nv = old + v;                      // NavUtils resolves it against getPackageName()
                } else if ("provider".equals(el) && "authorities".equals(attr)) {
                    StringBuilder sb = new StringBuilder();
                    for (String auth : v.split(";", -1)) {
                        if (sb.length() > 0) sb.append(';');
                        if (auth.isEmpty()) {
                            sb.append(auth);
                            continue;
                        }
                        String generic = renamedName(old, neu, auth);
                        String authNeu = authorityOverrides.getOrDefault(auth, generic);
                        authorityRenames.put(auth, authNeu);
                        sb.append(authNeu);
                        if (auth.equals(packageDerivedAuthority) && !generic.equals(authNeu)) {
                            sb.append(';').append(generic);
                        }
                    }
                    nv = sb.toString();
                } else if (perms.containsKey(v) && in(attr, PERMISSION_REFS)) {
                    nv = perms.get(v);
                } else if ("category".equals(el) && "name".equals(attr) && v.equals(old)) {
                    nv = neu;
                } else if (in(attr, "taskAffinity", "process") && (v.equals(old) || v.startsWith(old + "."))) {
                    nv = neu + v.substring(old.length());
                }
                if (nv == null || nv.equals(v)) continue;
                int idx = poolString(nv);
                put32(c, a + 8, idx);
                put16(c, a + 12, 8); c[a + 14] = 0; c[a + 15] = TYPE_STRING; put32(c, a + 16, idx);
                out.add(el + " " + attr + ": " + v + " -> " + nv);
            }
        }
        if (!renamed) throw new IOException("manifest package attribute not found on <manifest>");
        return out;
    }

    private static void putStringAttr(byte[] c, int a, int ns, int name, int value) {
        put32(c, a, ns); put32(c, a + 4, name); put32(c, a + 8, value);
        put16(c, a + 12, 8); c[a + 14] = 0; c[a + 15] = TYPE_STRING; put32(c, a + 16, value);
    }

    /** Resource XML can declare explicit intents, including the targets of Android preference rows. */
    int renameIntentTargets(String oldPackage, String newPackage) {
        int changed = 0;
        for (byte[] node : nodes) {
            if (u16(node, 0) != XML_START_ELEMENT || !"intent".equals(str(s32(node, NODE_HEADER + 4)))) continue;
            int attr = findAttr(node, "targetPackage");
            if (attr < 0 || !ANDROID_NS.equals(str(s32(node, attr)))
                    || !oldPackage.equals(stringValue(node, attr))) continue;
            putStringAttr(node, attr, s32(node, attr), s32(node, attr + 4), poolString(newPackage));
            changed++;
        }
        return changed;
    }

    /** Pool index of {@code s}, appended when missing (values need no resource-map slot). */
    private int poolString(String s) {
        int i = indexOf(s);
        if (i >= 0) return i;
        strings.add(s);
        poolDirty = true;
        return strings.size() - 1;
    }

    private static void putTyped(byte[] c, int a, int value) {
        put32(c, a + 8, -1);                    // no raw string: the typed value is the whole attribute
        put16(c, a + 12, 8);
        c[a + 14] = 0;
        c[a + 15] = TYPE_INT_DEC;
        put32(c, a + 16, value);
    }

    /**
     * Pool index of the attribute name {@code name} (resource id {@code resId}). Added at index ==
     * resource-map length when missing, because the map pairs ids with the first N strings by position;
     * every later reference shifts.
     */
    private int ensureAttrName(String name, int resId) {
        if (resIds == null) resIds = new int[0];
        for (int i = 0; i < resIds.length; i++) if (resIds[i] == resId) return i;
        int at = resIds.length;
        strings.add(at, name);
        poolDirty = true;
        for (byte[] c : nodes) shiftStringRefs(c, at);
        int[] grown = new int[at + 1];
        System.arraycopy(resIds, 0, grown, 0, at);
        grown[at] = resId;
        resIds = grown;
        return at;
    }

    /** A copy of START_ELEMENT {@code c} with one int attribute added in resource-id order. */
    private byte[] withAttribute(byte[] c, int ns, int name, int resId, int value) throws IOException {
        if (u16(c, NODE_HEADER + 10) != ATTR_SIZE) throw new IOException("unexpected attribute size " + u16(c, NODE_HEADER + 10));
        int n = attrCount(c), at = n;
        // aapt2 keeps attributes sorted by resource id; names without an id sort after all that have one.
        for (int i = 0; i < n; i++) {
            int nm = s32(c, attrOff(c, i) + 4);
            if (nm >= 0 && nm < resIds.length && resIds[nm] > resId || nm >= resIds.length) { at = i; break; }
        }
        int base = attrOff(c, 0), ins = base + at * ATTR_SIZE;
        byte[] out = new byte[c.length + ATTR_SIZE];
        System.arraycopy(c, 0, out, 0, ins);
        System.arraycopy(c, ins, out, ins + ATTR_SIZE, c.length - ins);
        put32(out, 4, out.length);
        put16(out, NODE_HEADER + 12, n + 1);
        // idIndex/classIndex/styleIndex are 1-based attribute positions; keep any that pointed past the insert.
        for (int f = NODE_HEADER + 14; f <= NODE_HEADER + 18; f += 2) if (u16(out, f) > at) put16(out, f, u16(out, f) + 1);
        put32(out, ins, ns);
        put32(out, ins + 4, name);
        putTyped(out, ins, value);
        return out;
    }

    /**
     * Removes attribute {@code attr} from every {@code <element>}; true when one was removed. The attribute's name
     * stays in the string pool (harmless); the node shrinks and its id/class/style indexes follow.
     */
    boolean removeAttribute(String element, String attr) {
        boolean any = false;
        for (int i = 0; i < nodes.size(); i++) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) != XML_START_ELEMENT || !element.equals(str(s32(c, NODE_HEADER + 4)))) continue;
            any |= removeAttrAt(i, attr);
        }
        return any;
    }

    static final int TYPE_FLOAT = 0x04;

    /**
     * Sets android:{@code attr} (resource id {@code resId}) to a typed value on every {@code <element>}: rewritten in
     * place, or inserted in resource-id order. Returns how many elements were set.
     */
    int setTypedAttr(String element, String attr, int resId, int type, int data) throws IOException {
        int nName = ensureAttrName(attr, resId);  // first: it may insert into the pool
        int ns = indexOf(ANDROID_NS);
        if (ns < 0) throw new IOException("manifest declares no android namespace");
        int count = 0;
        for (int i = 0; i < nodes.size(); i++) {
            byte[] c = nodes.get(i);
            if (u16(c, 0) != XML_START_ELEMENT || !element.equals(str(s32(c, NODE_HEADER + 4)))) continue;
            int a = findAttr(c, attr);
            if (a < 0) {
                c = withAttribute(c, ns, nName, resId, data);
                nodes.set(i, c);
                a = findAttr(c, attr);
            }
            put32(c, a + 8, -1);
            put16(c, a + 12, 8);
            c[a + 14] = 0;
            c[a + 15] = (byte) type;
            put32(c, a + 16, data);
            count++;
        }
        return count;
    }

    /** Removes attribute {@code attr} from the start element at node index {@code i}; true when it was there. */
    private boolean removeAttrAt(int i, String attr) {
        byte[] c = nodes.get(i);
        int size = u16(c, NODE_HEADER + 10), n = attrCount(c), at = -1;
        for (int k = 0; k < n && at < 0; k++) if (attr.equals(str(s32(c, attrOff(c, k) + 4)))) at = k;
        if (at < 0) return false;
        int del = attrOff(c, at);
        byte[] out = new byte[c.length - size];
        System.arraycopy(c, 0, out, 0, del);
        System.arraycopy(c, del + size, out, del, c.length - del - size);
        put32(out, 4, out.length);
        put16(out, NODE_HEADER + 12, n - 1);
        // idIndex/classIndex/styleIndex are 1-based positions: the removed one becomes 0, later ones move down.
        for (int f = NODE_HEADER + 14; f <= NODE_HEADER + 18; f += 2) {
            int v = u16(out, f);
            if (v == at + 1) put16(out, f, 0);
            else if (v > at + 1) put16(out, f, v - 1);
        }
        nodes.set(i, out);
        return true;
    }

    /** Add one to every string-pool reference in node {@code c} that is >= {@code at}. */
    private static void shiftStringRefs(byte[] c, int at) {
        int type = u16(c, 0);
        bump(c, 12, at);                                   // comment
        switch (type) {
            case XML_START_NAMESPACE: case XML_END_NAMESPACE: case XML_END_ELEMENT:
                bump(c, NODE_HEADER, at); bump(c, NODE_HEADER + 4, at);
                break;
            case XML_START_ELEMENT:
                bump(c, NODE_HEADER, at); bump(c, NODE_HEADER + 4, at);
                for (int i = 0; i < attrCount(c); i++) {
                    int a = attrOff(c, i);
                    bump(c, a, at); bump(c, a + 4, at); bump(c, a + 8, at);
                    if ((c[a + 15] & 0xff) == TYPE_STRING) bump(c, a + 16, at);
                }
                break;
            case XML_CDATA:
                bump(c, NODE_HEADER, at);
                if ((c[NODE_HEADER + 7] & 0xff) == TYPE_STRING) bump(c, NODE_HEADER + 8, at);
                break;
            default:
                break;                                     // unknown chunk kinds are carried through untouched
        }
    }

    private static void bump(byte[] c, int off, int at) {
        int v = s32(c, off);
        if (v >= at) put32(c, off, v + 1);
    }

    byte[] toBytes() {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        byte[] pool = poolDirty ? writePool() : poolBytes;
        o.write(pool, 0, pool.length);
        if (resIds != null) {
            byte[] map = new byte[8 + 4 * resIds.length];
            put16(map, 0, RES_XML_RESOURCE_MAP_TYPE); put16(map, 2, 8); put32(map, 4, map.length);
            for (int i = 0; i < resIds.length; i++) put32(map, 8 + 4 * i, resIds[i]);
            o.write(map, 0, map.length);
        }
        for (byte[] c : nodes) o.write(c, 0, c.length);
        byte[] body = o.toByteArray();
        byte[] out = new byte[8 + body.length];
        put16(out, 0, RES_XML_TYPE); put16(out, 2, 8); put32(out, 4, out.length);
        System.arraycopy(body, 0, out, 8, body.length);
        return out;
    }
}
