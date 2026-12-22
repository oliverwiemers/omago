#pragma once

#include <QString>
#include <QVariant>

// Enough YAML to read espanso's match files, which is all Omago reads it
// for: block mappings and sequences, one-line flow lists and maps, plain,
// quoted and block scalars (| and >, with their chomping), and comments.
// Anchors, tags and several documents in one file are not supported. Every
// scalar comes back as a string; a key without a value as an invalid
// QVariant.
namespace Yaml {

// A QVariantMap, QVariantList or QString; nothing, with the line, for text
// it can't read.
QVariant read(const QString &text, QString *error = nullptr);

// A string as a double-quoted YAML scalar, for writing.
QString quoted(const QString &text);

} // namespace Yaml
