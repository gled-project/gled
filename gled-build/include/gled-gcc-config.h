#ifndef GLED_GCC_CONFIG_H
#define GLED_GCC_CONFIG_H

namespace std {
template <>
struct hash<TString> {
  size_t operator()(const TString& str) const { return str.Hash(); }
};
}

#endif
