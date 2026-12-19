// qtc.h - tiny Qt-free replacements for the few Qt container classes used by the
// PockEmul source files we port (QByteArray / QMap subset). Not a general Qt clone.
#pragma once
#include <string>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <algorithm>
#include <cctype>

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

class QByteArray {
public:
    std::string s;
    QByteArray() {}
    QByteArray(const char *p, int n = -1) {
        if (p && n != 0) s.assign(p, n < 0 ? strlen(p) : (size_t)n);
    }
    QByteArray(int n, char c) { if (n > 0) s.assign((size_t)n, c); }
    QByteArray(const std::string &x) : s(x) {}

    int size() const { return (int)s.size(); }
    int length() const { return (int)s.size(); }
    bool isEmpty() const { return s.empty(); }
    void clear() { s.clear(); }
    const char *constData() const { return s.c_str(); }
    char *data() { return s.empty() ? &nul_ : &s[0]; }
    const char *data() const { return s.c_str(); }
    char at(int i) const { return (i >= 0 && i < (int)s.size()) ? s[(size_t)i] : 0; }
    char &operator[](int i) { return s[(size_t)i]; }
    char operator[](int i) const { return s[(size_t)i]; }
    char &operator[](size_t i) { return s[i]; }
    char operator[](size_t i) const { return s[i]; }

    QByteArray &append(char c) { s.push_back(c); return *this; }
    QByteArray &append(const char *p, int n = -1) {
        if (p) s.append(p, n < 0 ? strlen(p) : (size_t)n);
        return *this;
    }
    QByteArray &append(const QByteArray &b) { s += b.s; return *this; }
    QByteArray &prepend(char c) { s.insert(s.begin(), c); return *this; }
    QByteArray &prepend(const char *p) { if (p) s.insert(0, p); return *this; }
    QByteArray &prepend(const QByteArray &b) { s.insert(0, b.s); return *this; }

    QByteArray mid(int pos, int len = -1) const {
        if (pos < 0) pos = 0;
        if (pos >= (int)s.size()) return QByteArray();
        if (len < 0 || pos + len > (int)s.size()) len = (int)s.size() - pos;
        QByteArray r; r.s = s.substr((size_t)pos, (size_t)len); return r;
    }
    QByteArray left(int len) const {
        if (len <= 0) return QByteArray();
        if (len > (int)s.size()) len = (int)s.size();
        QByteArray r; r.s = s.substr(0, (size_t)len); return r;
    }
    QByteArray right(int len) const {
        if (len <= 0) return QByteArray();
        if (len > (int)s.size()) len = (int)s.size();
        QByteArray r; r.s = s.substr(s.size() - (size_t)len); return r;
    }
    QByteArray leftJustified(int width, char fill = ' ', bool truncate = false) const {
        std::string r = s;
        if ((int)r.size() > width) { if (truncate) r.resize((size_t)width); }
        else r.resize((size_t)width, fill);
        return QByteArray(r);
    }
    QByteArray rightJustified(int width, char fill = ' ') const {
        if ((int)s.size() >= width) return *this;
        return QByteArray(std::string((size_t)(width - (int)s.size()), fill) + s);
    }
    QByteArray trimmed() const {
        size_t a = 0, b = s.size();
        while (a < b && (unsigned char)s[a] <= ' ') a++;
        while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
        QByteArray r; r.s = s.substr(a, b - a); return r;
    }
    QByteArray toUpper() const {
        std::string r = s;
        for (char &c : r) c = (char)toupper((unsigned char)c);
        return QByteArray(r);
    }
    int indexOf(char c, int from = 0) const {
        if (from < 0) from = 0;
        size_t p = s.find(c, (size_t)from);
        return p == std::string::npos ? -1 : (int)p;
    }
    int indexOf(const char *p, int from = 0) const {
        if (!p) return -1;
        if (from < 0) from = 0;
        size_t q = s.find(p, (size_t)from);
        return q == std::string::npos ? -1 : (int)q;
    }
    bool contains(char c) const { return s.find(c) != std::string::npos; }
    bool contains(const char *p) const { return p && s.find(p) != std::string::npos; }
    QByteArray &remove(int pos, int len) {
        if (pos >= 0 && len > 0 && pos < (int)s.size())
            s.erase((size_t)pos, (size_t)std::min(len, (int)s.size() - pos));
        return *this;
    }
    QByteArray &insert(int pos, char c) {
        if (pos < 0) pos = 0;
        if (pos > (int)s.size()) pos = (int)s.size();
        s.insert(s.begin() + pos, c);
        return *this;
    }
    QByteArray &insert(int pos, const QByteArray &b) {
        if (pos < 0) pos = 0;
        if (pos > (int)s.size()) pos = (int)s.size();
        s.insert((size_t)pos, b.s);
        return *this;
    }
    QByteArray &replace(char before, const QByteArray &after) {
        std::string r;
        for (char c : s) { if (c == before) r += after.s; else r.push_back(c); }
        s.swap(r);
        return *this;
    }
    QByteArray &replace(int pos, int len, const QByteArray &after) {
        if (pos < 0) pos = 0;
        if (pos > (int)s.size()) pos = (int)s.size();
        if (len < 0 || pos + len > (int)s.size()) len = (int)s.size() - pos;
        s.replace((size_t)pos, (size_t)len, after.s);
        return *this;
    }
    QByteArray &fill(char c, int sz = -1) {
        if (sz >= 0) s.assign((size_t)sz, c);
        else std::fill(s.begin(), s.end(), c);
        return *this;
    }
    int count(char c) const { int n = 0; for (char x : s) if (x == c) n++; return n; }
    int count() const { return (int)s.size(); }
    QByteArray toHex() const {
        static const char *h = "0123456789abcdef";
        std::string r; r.reserve(s.size() * 2);
        for (unsigned char c : s) { r.push_back(h[c >> 4]); r.push_back(h[c & 15]); }
        return QByteArray(r);
    }

    QByteArray operator+(const QByteArray &o) const { QByteArray r(*this); r.s += o.s; return r; }
    QByteArray operator+(const char *p) const { QByteArray r(*this); if (p) r.s += p; return r; }
    friend QByteArray operator+(const char *p, const QByteArray &b) {
        QByteArray r; if (p) r.s = p; r.s += b.s; return r;
    }
    QByteArray &operator+=(const QByteArray &o) { s += o.s; return *this; }
    QByteArray &operator+=(const char *p) { if (p) s += p; return *this; }
    QByteArray &operator+=(char c) { s.push_back(c); return *this; }
    bool operator==(const QByteArray &o) const { return s == o.s; }
    bool operator!=(const QByteArray &o) const { return s != o.s; }
    bool operator==(const char *p) const { return p && s == p; }
    bool operator!=(const char *p) const { return !(*this == p); }
    bool operator<(const QByteArray &o) const { return s < o.s; }
private:
    char nul_ = 0;
};

template <class K, class V>
class QMap {
public:
    typedef typename std::map<K, V>::const_iterator base_it;
    struct const_iterator {
        base_it it, endIt;
        const_iterator() {}
        const_iterator(base_it i, base_it e) : it(i), endIt(e) {}
        K key() const { return it == endIt ? K() : it->first; }
        V value() const { return it == endIt ? V() : it->second; }
        const_iterator &operator++() { if (it != endIt) ++it; return *this; }
        const_iterator &operator--() { --it; return *this; }
        const_iterator operator--(int) { const_iterator t(*this); --(*this); return t; }
        const_iterator operator++(int) { const_iterator t(*this); ++(*this); return t; }
        bool operator==(const const_iterator &o) const { return it == o.it; }
        bool operator!=(const const_iterator &o) const { return it != o.it; }
    };
    std::map<K, V> m;
    const_iterator begin() const { return const_iterator(m.begin(), m.end()); }
    const_iterator end() const { return const_iterator(m.end(), m.end()); }
    const_iterator lowerBound(const K &k) const { return const_iterator(m.lower_bound(k), m.end()); }
    bool isEmpty() const { return m.empty(); }
    void clear() { m.clear(); }
    void insert(const K &k, const V &v) { m[k] = v; }
    int size() const { return (int)m.size(); }
    bool contains(const K &k) const { return m.find(k) != m.end(); }
    const V operator[](const K &k) const {
        typename std::map<K, V>::const_iterator it = m.find(k);
        return it == m.end() ? V() : it->second;
    }
    V &operator[](const K &k) { return m[k]; }
};