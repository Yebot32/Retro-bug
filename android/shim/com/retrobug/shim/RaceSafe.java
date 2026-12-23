// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// An old library that keeps lists in an unguarded map and loops over them from several threads at once throws
// ConcurrentModificationException on today's many-core devices. This stands in for that map: lists come back
// thread-safe, loop over a snapshot, and still allow removal inside the loop. No Android imports.
package com.retrobug.shim;

import java.util.AbstractList;
import java.util.AbstractMap;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class RaceSafe extends AbstractMap<Object, Object> {
    private final Map<Object, Object> real;

    private RaceSafe(Map<Object, Object> real) {
        this.real = real;
    }

    static Map<Object, Object> guard(Map<Object, Object> map) {
        return map instanceof RaceSafe ? map : new RaceSafe(map);
    }

    /** For a library that starts a thread per request and asks every frame: a few at a time, the rest dropped. */
    static java.util.concurrent.ExecutorService cappedPool() {
        java.util.concurrent.ThreadPoolExecutor pool = new java.util.concurrent.ThreadPoolExecutor(8, 8, 30,
                java.util.concurrent.TimeUnit.SECONDS, new java.util.concurrent.ArrayBlockingQueue<Runnable>(32),
                new java.util.concurrent.ThreadPoolExecutor.DiscardPolicy());
        pool.allowCoreThreadTimeOut(true);
        return pool;
    }

    @Override public synchronized Object get(Object key) { return view(real.get(key)); }
    @Override public synchronized Object put(Object key, Object value) {
        return view(real.put(key, value instanceof View ? ((View) value).list : value));
    }
    @Override public synchronized Object remove(Object key) { return view(real.remove(key)); }
    @Override public synchronized boolean containsKey(Object key) { return real.containsKey(key); }
    @Override public synchronized int size() { return real.size(); }
    @Override public synchronized void clear() { real.clear(); }
    @Override public synchronized Set<Entry<Object, Object>> entrySet() {
        Map<Object, Object> copy = new java.util.LinkedHashMap<>();
        for (Entry<Object, Object> e : real.entrySet()) copy.put(e.getKey(), view(e.getValue()));
        return copy.entrySet();
    }

    @SuppressWarnings("unchecked")
    private static Object view(Object value) {
        return value instanceof List ? new View((List<Object>) value) : value;
    }

    /** The library's own list, every access locked on it. */
    private static final class View extends AbstractList<Object> {
        final List<Object> list;

        View(List<Object> list) {
            this.list = list;
        }

        @Override public Object get(int i) { synchronized (list) { return list.get(i); } }
        @Override public int size() { synchronized (list) { return list.size(); } }
        @Override public void add(int i, Object o) { synchronized (list) { list.add(i, o); } }
        @Override public boolean add(Object o) { synchronized (list) { return list.add(o); } }
        @Override public Object set(int i, Object o) { synchronized (list) { return list.set(i, o); } }
        @Override public Object remove(int i) { synchronized (list) { return list.remove(i); } }

        @Override public Iterator<Object> iterator() {
            final Iterator<Object> snapshot;
            synchronized (list) { snapshot = new ArrayList<>(list).iterator(); }
            return new Iterator<Object>() {
                private Object last;

                @Override public boolean hasNext() { return snapshot.hasNext(); }
                @Override public Object next() { return last = snapshot.next(); }
                @Override public void remove() {
                    synchronized (list) { list.remove(last); }
                }
            };
        }
    }
}
