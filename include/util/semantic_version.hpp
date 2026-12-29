#ifndef SEMANTIC_VERSION_HPP
#define SEMANTIC_VERSION_HPP

#include <cstdint>
#include <string>


/**
 * Semantic version object.
 *
 * Can easily convert between a string and itself.
 */
class SemanticVersion
{
public:
    /**
     * Create a new SemanticVersion object.
     *
     * @param versionString String that contains a version number, e.g.: "v1.5.23".
     */
    SemanticVersion(const std::string &versionString);

    /**
     * Convert the SemanticVersion object to a string.
     *
     * @return Semantic version string, e.g.: "v1.5.23".
     */
    std::string String();

    /**
     * Convert the SemanticVersion object to a char*.
     *
     * @return Semantic version string, e.g.: "v1.5.23"; valid until the next call or until this object is destroyed.
     */
    const char *CString();

    /** Whether the text held a version ("ba72868", a build without a tag, does not). */
    bool IsValid() const { return m_valid; }

    /** Whether this is a pre-release, e.g. "v2.0.0-rc.35". */
    bool IsPreRelease() const { return !m_extra.empty(); }

    static int Compare(const SemanticVersion &sv1, const SemanticVersion &sv2);

    // All of the comparison operators; pre-releases in semver order (rc.9 < rc.10 < the release).
    friend bool operator==(const SemanticVersion &sv1, const SemanticVersion &sv2);
    friend bool operator!=(const SemanticVersion &sv1, const SemanticVersion &sv2);
    friend bool operator>(const SemanticVersion &sv1, const SemanticVersion &sv2);
    friend bool operator<(const SemanticVersion &sv1, const SemanticVersion &sv2);
    friend bool operator>=(const SemanticVersion &sv1, const SemanticVersion &sv2);
    friend bool operator<=(const SemanticVersion &sv1, const SemanticVersion &sv2);

private:
    uint16_t m_major;
    uint16_t m_minor;
    uint16_t m_patch;
    std::string m_extra;
    bool m_valid = false;
    std::string m_string; // for CString()
};

bool operator==(const SemanticVersion &sv1, const SemanticVersion &sv2);
bool operator!=(const SemanticVersion &sv1, const SemanticVersion &sv2);
bool operator>(const SemanticVersion &sv1, const SemanticVersion &sv2);
bool operator<(const SemanticVersion &sv1, const SemanticVersion &sv2);
bool operator>=(const SemanticVersion &sv1, const SemanticVersion &sv2);
bool operator<=(const SemanticVersion &sv1, const SemanticVersion &sv2);

#endif // SEMANTIC_VERSION_HPP
