#include "lexer.h"

#include <QSet>
#include <QString>
#include <initializer_list>

namespace {

constexpr quint16 ModeNormal = 0;
constexpr quint16 ModeBlockComment = 1;
constexpr quint16 ModeTemplateString = 2;

struct CLikeConfig {
    const QSet<QString> *keywords = nullptr;
    const QSet<QString> *types = nullptr;
    bool slashLineComment = true;
    bool hashLineComment = false;
    bool blockComment = true;
    bool doubleQuote = true;
    bool singleQuote = true;
    bool backtick = false;
    bool backtickRaw = false;
    bool capitalizedTypes = false;
    bool dollarVariables = false;
    bool preprocessor = false;
    bool annotations = false;
    bool dashLineComment = false;
};

const QSet<QString> &cppKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("alignas"), QStringLiteral("alignof"), QStringLiteral("and"),
        QStringLiteral("and_eq"), QStringLiteral("asm"), QStringLiteral("auto"),
        QStringLiteral("bitand"), QStringLiteral("bitor"), QStringLiteral("break"),
        QStringLiteral("case"), QStringLiteral("catch"), QStringLiteral("class"),
        QStringLiteral("compl"), QStringLiteral("concept"), QStringLiteral("const"),
        QStringLiteral("consteval"), QStringLiteral("constexpr"), QStringLiteral("constinit"),
        QStringLiteral("const_cast"), QStringLiteral("continue"), QStringLiteral("co_await"),
        QStringLiteral("co_return"), QStringLiteral("co_yield"), QStringLiteral("decltype"),
        QStringLiteral("default"), QStringLiteral("delete"), QStringLiteral("do"),
        QStringLiteral("dynamic_cast"), QStringLiteral("else"), QStringLiteral("enum"),
        QStringLiteral("explicit"), QStringLiteral("export"), QStringLiteral("extern"),
        QStringLiteral("false"), QStringLiteral("for"), QStringLiteral("friend"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("inline"),
        QStringLiteral("mutable"), QStringLiteral("namespace"), QStringLiteral("new"),
        QStringLiteral("noexcept"), QStringLiteral("not"), QStringLiteral("not_eq"),
        QStringLiteral("nullptr"), QStringLiteral("operator"), QStringLiteral("or"),
        QStringLiteral("or_eq"), QStringLiteral("private"), QStringLiteral("protected"),
        QStringLiteral("public"), QStringLiteral("register"), QStringLiteral("reinterpret_cast"),
        QStringLiteral("requires"), QStringLiteral("return"), QStringLiteral("sizeof"),
        QStringLiteral("static"), QStringLiteral("static_assert"), QStringLiteral("static_cast"),
        QStringLiteral("struct"), QStringLiteral("switch"), QStringLiteral("template"),
        QStringLiteral("this"), QStringLiteral("thread_local"), QStringLiteral("throw"),
        QStringLiteral("true"), QStringLiteral("try"), QStringLiteral("typedef"),
        QStringLiteral("typeid"), QStringLiteral("typename"), QStringLiteral("union"),
        QStringLiteral("using"), QStringLiteral("virtual"), QStringLiteral("volatile"),
        QStringLiteral("while"), QStringLiteral("xor"), QStringLiteral("xor_eq")
    };
    return words;
}

const QSet<QString> &cppTypes()
{
    static const QSet<QString> words{
        QStringLiteral("bool"), QStringLiteral("char"), QStringLiteral("char8_t"),
        QStringLiteral("char16_t"), QStringLiteral("char32_t"), QStringLiteral("double"),
        QStringLiteral("float"), QStringLiteral("int"), QStringLiteral("long"),
        QStringLiteral("short"), QStringLiteral("signed"), QStringLiteral("size_t"),
        QStringLiteral("unsigned"), QStringLiteral("void"), QStringLiteral("wchar_t"),
        QStringLiteral("int8_t"), QStringLiteral("int16_t"), QStringLiteral("int32_t"),
        QStringLiteral("int64_t"), QStringLiteral("uint8_t"), QStringLiteral("uint16_t"),
        QStringLiteral("uint32_t"), QStringLiteral("uint64_t"), QStringLiteral("string"),
        QStringLiteral("vector"), QStringLiteral("map"), QStringLiteral("set")
    };
    return words;
}

const QSet<QString> &rustKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("as"), QStringLiteral("async"), QStringLiteral("await"),
        QStringLiteral("break"), QStringLiteral("const"), QStringLiteral("continue"),
        QStringLiteral("crate"), QStringLiteral("dyn"), QStringLiteral("else"),
        QStringLiteral("enum"), QStringLiteral("extern"), QStringLiteral("false"),
        QStringLiteral("fn"), QStringLiteral("for"), QStringLiteral("if"),
        QStringLiteral("impl"), QStringLiteral("in"), QStringLiteral("let"),
        QStringLiteral("loop"), QStringLiteral("match"), QStringLiteral("mod"),
        QStringLiteral("move"), QStringLiteral("mut"), QStringLiteral("pub"),
        QStringLiteral("ref"), QStringLiteral("return"), QStringLiteral("self"),
        QStringLiteral("Self"), QStringLiteral("static"), QStringLiteral("struct"),
        QStringLiteral("super"), QStringLiteral("trait"), QStringLiteral("true"),
        QStringLiteral("type"), QStringLiteral("union"), QStringLiteral("unsafe"),
        QStringLiteral("use"), QStringLiteral("where"), QStringLiteral("while")
    };
    return words;
}

const QSet<QString> &rustTypes()
{
    static const QSet<QString> words{
        QStringLiteral("bool"), QStringLiteral("char"), QStringLiteral("str"),
        QStringLiteral("String"), QStringLiteral("u8"), QStringLiteral("u16"),
        QStringLiteral("u32"), QStringLiteral("u64"), QStringLiteral("u128"),
        QStringLiteral("usize"), QStringLiteral("i8"), QStringLiteral("i16"),
        QStringLiteral("i32"), QStringLiteral("i64"), QStringLiteral("i128"),
        QStringLiteral("isize"), QStringLiteral("f32"), QStringLiteral("f64"),
        QStringLiteral("Vec"), QStringLiteral("Option"), QStringLiteral("Result"),
        QStringLiteral("Box")
    };
    return words;
}

const QSet<QString> &goKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("break"), QStringLiteral("case"), QStringLiteral("chan"),
        QStringLiteral("const"), QStringLiteral("continue"), QStringLiteral("default"),
        QStringLiteral("defer"), QStringLiteral("else"), QStringLiteral("fallthrough"),
        QStringLiteral("for"), QStringLiteral("func"), QStringLiteral("go"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("import"),
        QStringLiteral("interface"), QStringLiteral("map"), QStringLiteral("package"),
        QStringLiteral("range"), QStringLiteral("return"), QStringLiteral("select"),
        QStringLiteral("struct"), QStringLiteral("switch"), QStringLiteral("type"),
        QStringLiteral("var")
    };
    return words;
}

const QSet<QString> &goTypes()
{
    static const QSet<QString> words{
        QStringLiteral("bool"), QStringLiteral("byte"), QStringLiteral("complex64"),
        QStringLiteral("complex128"), QStringLiteral("error"), QStringLiteral("float32"),
        QStringLiteral("float64"), QStringLiteral("int"), QStringLiteral("int8"),
        QStringLiteral("int16"), QStringLiteral("int32"), QStringLiteral("int64"),
        QStringLiteral("rune"), QStringLiteral("string"), QStringLiteral("uint"),
        QStringLiteral("uint8"), QStringLiteral("uint16"), QStringLiteral("uint32"),
        QStringLiteral("uint64"), QStringLiteral("uintptr"), QStringLiteral("any")
    };
    return words;
}

const QSet<QString> &javaKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("abstract"), QStringLiteral("assert"), QStringLiteral("boolean"),
        QStringLiteral("break"), QStringLiteral("byte"), QStringLiteral("case"),
        QStringLiteral("catch"), QStringLiteral("char"), QStringLiteral("class"),
        QStringLiteral("const"), QStringLiteral("continue"), QStringLiteral("default"),
        QStringLiteral("do"), QStringLiteral("double"), QStringLiteral("else"),
        QStringLiteral("enum"), QStringLiteral("extends"), QStringLiteral("final"),
        QStringLiteral("finally"), QStringLiteral("float"), QStringLiteral("for"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("implements"),
        QStringLiteral("import"), QStringLiteral("instanceof"), QStringLiteral("int"),
        QStringLiteral("interface"), QStringLiteral("long"), QStringLiteral("native"),
        QStringLiteral("new"), QStringLiteral("package"), QStringLiteral("private"),
        QStringLiteral("protected"), QStringLiteral("public"), QStringLiteral("record"),
        QStringLiteral("return"), QStringLiteral("short"), QStringLiteral("static"),
        QStringLiteral("strictfp"), QStringLiteral("super"), QStringLiteral("switch"),
        QStringLiteral("synchronized"), QStringLiteral("this"), QStringLiteral("throw"),
        QStringLiteral("throws"), QStringLiteral("transient"), QStringLiteral("try"),
        QStringLiteral("var"), QStringLiteral("void"), QStringLiteral("volatile"),
        QStringLiteral("while"), QStringLiteral("true"), QStringLiteral("false"),
        QStringLiteral("null")
    };
    return words;
}

const QSet<QString> &javaTypes()
{
    static const QSet<QString> words{
        QStringLiteral("String"), QStringLiteral("Object"), QStringLiteral("Integer"),
        QStringLiteral("Long"), QStringLiteral("Double"), QStringLiteral("Float"),
        QStringLiteral("Boolean"), QStringLiteral("List"), QStringLiteral("Map"),
        QStringLiteral("Set"), QStringLiteral("Optional")
    };
    return words;
}

const QSet<QString> &csharpKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("abstract"), QStringLiteral("as"), QStringLiteral("async"),
        QStringLiteral("await"), QStringLiteral("base"), QStringLiteral("bool"),
        QStringLiteral("break"), QStringLiteral("byte"), QStringLiteral("case"),
        QStringLiteral("catch"), QStringLiteral("char"), QStringLiteral("checked"),
        QStringLiteral("class"), QStringLiteral("const"), QStringLiteral("continue"),
        QStringLiteral("decimal"), QStringLiteral("default"), QStringLiteral("delegate"),
        QStringLiteral("do"), QStringLiteral("double"), QStringLiteral("else"),
        QStringLiteral("enum"), QStringLiteral("event"), QStringLiteral("explicit"),
        QStringLiteral("extern"), QStringLiteral("false"), QStringLiteral("finally"),
        QStringLiteral("fixed"), QStringLiteral("float"), QStringLiteral("for"),
        QStringLiteral("foreach"), QStringLiteral("goto"), QStringLiteral("if"),
        QStringLiteral("implicit"), QStringLiteral("in"), QStringLiteral("int"),
        QStringLiteral("interface"), QStringLiteral("internal"), QStringLiteral("is"),
        QStringLiteral("lock"), QStringLiteral("long"), QStringLiteral("namespace"),
        QStringLiteral("new"), QStringLiteral("null"), QStringLiteral("object"),
        QStringLiteral("operator"), QStringLiteral("out"), QStringLiteral("override"),
        QStringLiteral("params"), QStringLiteral("private"), QStringLiteral("protected"),
        QStringLiteral("public"), QStringLiteral("readonly"), QStringLiteral("ref"),
        QStringLiteral("return"), QStringLiteral("sbyte"), QStringLiteral("sealed"),
        QStringLiteral("short"), QStringLiteral("sizeof"), QStringLiteral("stackalloc"),
        QStringLiteral("static"), QStringLiteral("string"), QStringLiteral("struct"),
        QStringLiteral("switch"), QStringLiteral("this"), QStringLiteral("throw"),
        QStringLiteral("true"), QStringLiteral("try"), QStringLiteral("typeof"),
        QStringLiteral("uint"), QStringLiteral("ulong"), QStringLiteral("unchecked"),
        QStringLiteral("unsafe"), QStringLiteral("ushort"), QStringLiteral("using"),
        QStringLiteral("var"), QStringLiteral("virtual"), QStringLiteral("void"),
        QStringLiteral("volatile"), QStringLiteral("while")
    };
    return words;
}

const QSet<QString> &csharpTypes()
{
    static const QSet<QString> words{
        QStringLiteral("String"), QStringLiteral("Object"), QStringLiteral("Int32"),
        QStringLiteral("Int64"), QStringLiteral("Double"), QStringLiteral("Boolean"),
        QStringLiteral("List"), QStringLiteral("Dictionary"), QStringLiteral("Task")
    };
    return words;
}

const QSet<QString> &javascriptKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("as"), QStringLiteral("async"), QStringLiteral("await"),
        QStringLiteral("break"), QStringLiteral("case"), QStringLiteral("catch"),
        QStringLiteral("class"), QStringLiteral("const"), QStringLiteral("continue"),
        QStringLiteral("debugger"), QStringLiteral("default"), QStringLiteral("delete"),
        QStringLiteral("do"), QStringLiteral("else"), QStringLiteral("enum"),
        QStringLiteral("export"), QStringLiteral("extends"), QStringLiteral("false"),
        QStringLiteral("finally"), QStringLiteral("for"), QStringLiteral("from"),
        QStringLiteral("function"), QStringLiteral("get"), QStringLiteral("if"),
        QStringLiteral("implements"), QStringLiteral("import"), QStringLiteral("in"),
        QStringLiteral("instanceof"), QStringLiteral("interface"), QStringLiteral("let"),
        QStringLiteral("new"), QStringLiteral("null"), QStringLiteral("of"),
        QStringLiteral("private"), QStringLiteral("protected"), QStringLiteral("public"),
        QStringLiteral("return"), QStringLiteral("set"), QStringLiteral("static"),
        QStringLiteral("super"), QStringLiteral("switch"), QStringLiteral("this"),
        QStringLiteral("throw"), QStringLiteral("true"), QStringLiteral("try"),
        QStringLiteral("type"), QStringLiteral("typeof"), QStringLiteral("undefined"),
        QStringLiteral("var"), QStringLiteral("void"), QStringLiteral("while"),
        QStringLiteral("with"), QStringLiteral("yield")
    };
    return words;
}

const QSet<QString> &javascriptTypes()
{
    static const QSet<QString> words{
        QStringLiteral("Array"), QStringLiteral("Boolean"), QStringLiteral("Date"),
        QStringLiteral("Error"), QStringLiteral("Map"), QStringLiteral("Number"),
        QStringLiteral("Object"), QStringLiteral("Promise"), QStringLiteral("RegExp"),
        QStringLiteral("Set"), QStringLiteral("String"), QStringLiteral("Symbol"),
        QStringLiteral("bigint"), QStringLiteral("boolean"), QStringLiteral("number"),
        QStringLiteral("string"), QStringLiteral("symbol")
    };
    return words;
}

const QSet<QString> &phpKeywords()
{
    static const QSet<QString> words{
        QStringLiteral("abstract"), QStringLiteral("and"), QStringLiteral("array"),
        QStringLiteral("as"), QStringLiteral("break"), QStringLiteral("callable"),
        QStringLiteral("case"), QStringLiteral("catch"), QStringLiteral("class"),
        QStringLiteral("clone"), QStringLiteral("const"), QStringLiteral("continue"),
        QStringLiteral("declare"), QStringLiteral("default"), QStringLiteral("do"),
        QStringLiteral("echo"), QStringLiteral("else"), QStringLiteral("elseif"),
        QStringLiteral("empty"), QStringLiteral("enddeclare"), QStringLiteral("endfor"),
        QStringLiteral("endforeach"), QStringLiteral("endif"), QStringLiteral("endswitch"),
        QStringLiteral("endwhile"), QStringLiteral("enum"), QStringLiteral("eval"),
        QStringLiteral("exit"), QStringLiteral("extends"), QStringLiteral("false"),
        QStringLiteral("final"), QStringLiteral("finally"), QStringLiteral("fn"),
        QStringLiteral("for"), QStringLiteral("foreach"), QStringLiteral("function"),
        QStringLiteral("global"), QStringLiteral("goto"), QStringLiteral("if"),
        QStringLiteral("implements"), QStringLiteral("include"), QStringLiteral("include_once"),
        QStringLiteral("instanceof"), QStringLiteral("interface"), QStringLiteral("isset"),
        QStringLiteral("list"), QStringLiteral("match"), QStringLiteral("namespace"),
        QStringLiteral("new"), QStringLiteral("null"), QStringLiteral("or"),
        QStringLiteral("print"), QStringLiteral("private"), QStringLiteral("protected"),
        QStringLiteral("public"), QStringLiteral("readonly"), QStringLiteral("require"),
        QStringLiteral("require_once"), QStringLiteral("return"), QStringLiteral("static"),
        QStringLiteral("switch"), QStringLiteral("throw"), QStringLiteral("trait"),
        QStringLiteral("true"), QStringLiteral("try"), QStringLiteral("unset"),
        QStringLiteral("use"), QStringLiteral("var"), QStringLiteral("while"),
        QStringLiteral("xor"), QStringLiteral("yield")
    };
    return words;
}

const QSet<QString> &phpTypes()
{
    static const QSet<QString> words{
        QStringLiteral("bool"), QStringLiteral("float"), QStringLiteral("int"),
        QStringLiteral("iterable"), QStringLiteral("mixed"), QStringLiteral("object"),
        QStringLiteral("string"), QStringLiteral("void"), QStringLiteral("never")
    };
    return words;
}

bool isOperatorChar(QChar c)
{
    static const QString chars = QStringLiteral("+-*/%=<>!&|^~?:;,.(){}[]@#\\");
    return chars.contains(c);
}

bool isSpace(QChar c)
{
    return c.isSpace();
}

int scanQuoted(const QString &line, int start, QChar quote, bool allowEscape, bool *closed)
{
    const int n = line.size();
    int i = start + 1;
    while (i < n) {
        const QChar c = line.at(i);
        if (allowEscape && c == QLatin1Char('\\') && i + 1 < n) {
            i += 2;
            continue;
        }
        if (c == quote) {
            if (closed)
                *closed = true;
            return i + 1;
        }
        ++i;
    }
    if (closed)
        *closed = false;
    return n;
}

LexerState lexCLike(const QString &line, const LexerState &inputState, QVector<Token> *tokens,
                    const CLikeConfig &config)
{
    LexerState state = inputState;
    const int n = line.size();
    int i = 0;

    if (state.mode == ModeBlockComment) {
        const int end = line.indexOf(QStringLiteral("*/"));
        if (end < 0) {
            appendToken(tokens, 0, n, TokenKind::Comment);
            return state;
        }
        appendToken(tokens, 0, end + 2, TokenKind::Comment);
        state = LexerState{};
        i = end + 2;
    } else if (state.mode == ModeTemplateString) {
        bool closed = false;
        int j = 0;
        while (j < n) {
            const QChar c = line.at(j);
            if (!config.backtickRaw && c == QLatin1Char('\\') && j + 1 < n) {
                j += 2;
                continue;
            }
            if (c == QLatin1Char('`')) {
                closed = true;
                ++j;
                break;
            }
            ++j;
        }
        appendToken(tokens, 0, j, TokenKind::String);
        if (!closed)
            return state;
        state = LexerState{};
        i = j;
    }

    while (i < n) {
        const QChar c = line.at(i);

        if (isSpace(c)) {
            ++i;
            continue;
        }

        if (config.slashLineComment && c == QLatin1Char('/') && i + 1 < n
            && line.at(i + 1) == QLatin1Char('/')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (config.dashLineComment && c == QLatin1Char('-') && i + 1 < n
            && line.at(i + 1) == QLatin1Char('-')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (config.hashLineComment && c == QLatin1Char('#')) {
            appendToken(tokens, i, n - i, TokenKind::Comment);
            break;
        }
        if (config.preprocessor && c == QLatin1Char('#') && i == 0) {
            appendToken(tokens, i, n - i, TokenKind::Keyword);
            break;
        }
        if (config.blockComment && c == QLatin1Char('/') && i + 1 < n
            && line.at(i + 1) == QLatin1Char('*')) {
            const int end = line.indexOf(QStringLiteral("*/"), i + 2);
            if (end < 0) {
                appendToken(tokens, i, n - i, TokenKind::Comment);
                state.mode = ModeBlockComment;
                return state;
            }
            appendToken(tokens, i, end + 2 - i, TokenKind::Comment);
            i = end + 2;
            continue;
        }

        if (config.dollarVariables && c == QLatin1Char('$') && i + 1 < n
            && isIdentifierStart(line.at(i + 1))) {
            int j = i + 2;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Type);
            i = j;
            continue;
        }
        if (config.annotations && c == QLatin1Char('@') && i + 1 < n
            && isIdentifierStart(line.at(i + 1))) {
            int j = i + 2;
            while (j < n && (isIdentifierPart(line.at(j)) || line.at(j) == QLatin1Char('.')))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Function);
            i = j;
            continue;
        }

        if (c == QLatin1Char('"') && config.doubleQuote) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, true, &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            i = end;
            continue;
        }
        if (c == QLatin1Char('\'') && config.singleQuote) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, true, &closed);
            if (closed) {
                appendToken(tokens, i, end - i, TokenKind::String);
                i = end;
            } else {
                appendToken(tokens, i, 1, TokenKind::Operator);
                ++i;
            }
            continue;
        }
        if (c == QLatin1Char('`') && config.backtick) {
            bool closed = false;
            const int end = scanQuoted(line, i, c, !config.backtickRaw, &closed);
            appendToken(tokens, i, end - i, TokenKind::String);
            if (!closed) {
                state.mode = ModeTemplateString;
                return state;
            }
            i = end;
            continue;
        }

        if (c.isDigit() || (c == QLatin1Char('.') && i + 1 < n && line.at(i + 1).isDigit())) {
            int j = i;
            if (line.mid(j, 2).toLower() == QStringLiteral("0x")
                || line.mid(j, 2).toLower() == QStringLiteral("0b")) {
                j += 2;
                while (j < n && (line.at(j).isLetterOrNumber() || line.at(j) == QLatin1Char('_')))
                    ++j;
            } else {
                while (j < n && (line.at(j).isDigit() || line.at(j) == QLatin1Char('_')))
                    ++j;
                if (j < n && line.at(j) == QLatin1Char('.')) {
                    ++j;
                    while (j < n && line.at(j).isDigit())
                        ++j;
                }
                if (j < n && (line.at(j) == QLatin1Char('e') || line.at(j) == QLatin1Char('E'))) {
                    ++j;
                    if (j < n && (line.at(j) == QLatin1Char('+') || line.at(j) == QLatin1Char('-')))
                        ++j;
                    while (j < n && line.at(j).isDigit())
                        ++j;
                }
                while (j < n && (line.at(j).isLetter() || line.at(j) == QLatin1Char('_')))
                    ++j;
            }
            appendToken(tokens, i, j - i, TokenKind::Number);
            i = j;
            continue;
        }

        if (isIdentifierStart(c)) {
            int j = i + 1;
            while (j < n && isIdentifierPart(line.at(j)))
                ++j;
            const QString word = line.mid(i, j - i);
            int next = j;
            while (next < n && isSpace(line.at(next)))
                ++next;
            if (config.keywords && config.keywords->contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Keyword);
            } else if (config.types && config.types->contains(word)) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            } else if (next < n && line.at(next) == QLatin1Char('(')) {
                appendToken(tokens, i, j - i, TokenKind::Function);
            } else if (config.capitalizedTypes && !word.isEmpty() && word.at(0).isUpper()) {
                appendToken(tokens, i, j - i, TokenKind::Type);
            }
            i = j;
            continue;
        }

        if (isOperatorChar(c)) {
            int j = i + 1;
            while (j < n && isOperatorChar(line.at(j))
                   && !(line.at(j) == QLatin1Char('/') && j + 1 < n
                        && (line.at(j + 1) == QLatin1Char('/') || line.at(j + 1) == QLatin1Char('*'))))
                ++j;
            appendToken(tokens, i, j - i, TokenKind::Operator);
            i = j;
            continue;
        }
        ++i;
    }

    return state;
}

QSet<QString> makeWords(std::initializer_list<const char *> list)
{
    QSet<QString> words;
    for (const char *word : list)
        words.insert(QString::fromLatin1(word));
    return words;
}

const QSet<QString> &typescriptKeywords()
{
    static const QSet<QString> words = makeWords({
        "abstract", "any", "as", "asserts", "async", "await", "bigint", "boolean", "break",
        "case", "catch", "class", "const", "constructor", "continue", "debugger", "declare",
        "default", "delete", "do", "else", "enum", "export", "extends", "false", "finally",
        "for", "from", "function", "get", "if", "implements", "import", "in", "infer",
        "instanceof", "interface", "is", "keyof", "let", "module", "namespace", "never", "new",
        "null", "number", "object", "of", "override", "private", "protected", "public",
        "readonly", "return", "satisfies", "set", "static", "string", "super", "switch",
        "symbol", "this", "throw", "true", "try", "type", "typeof", "undefined", "unique",
        "unknown", "var", "void", "while", "with", "yield"
    });
    return words;
}

const QSet<QString> &typescriptTypes()
{
    static const QSet<QString> words = makeWords({
        "Array", "Record", "Partial", "Required", "Readonly", "Pick", "Omit", "Promise",
        "Map", "Set", "Date", "Error", "RegExp", "Function", "Symbol", "Object"
    });
    return words;
}

const QSet<QString> &kotlinKeywords()
{
    static const QSet<QString> words = makeWords({
        "abstract", "actual", "annotation", "as", "break", "by", "catch", "class", "companion",
        "const", "constructor", "continue", "crossinline", "data", "do", "else", "enum",
        "expect", "external", "false", "final", "finally", "for", "fun", "get", "if", "import",
        "in", "infix", "init", "inline", "inner", "interface", "internal", "is", "lateinit",
        "noinline", "object", "open", "operator", "out", "override", "package", "private",
        "protected", "public", "reified", "return", "sealed", "set", "super", "suspend",
        "tailrec", "this", "throw", "true", "try", "typealias", "val", "var", "vararg", "when",
        "where", "while"
    });
    return words;
}

const QSet<QString> &kotlinTypes()
{
    static const QSet<QString> words = makeWords({
        "Boolean", "Byte", "Short", "Int", "Long", "Float", "Double", "Char", "String", "Any",
        "Unit", "Nothing", "Array", "List", "MutableList", "Map", "MutableMap", "Set",
        "MutableSet", "Pair", "Triple"
    });
    return words;
}

const QSet<QString> &swiftKeywords()
{
    static const QSet<QString> words = makeWords({
        "actor", "as", "associatedtype", "async", "await", "break", "case", "catch", "class",
        "continue", "default", "defer", "deinit", "do", "else", "enum", "extension", "fallthrough",
        "false", "fileprivate", "final", "for", "func", "guard", "if", "import", "in", "init",
        "inout", "internal", "is", "lazy", "let", "mutating", "new", "nil", "nonmutating", "open",
        "operator", "override", "private", "protocol", "public", "repeat", "rethrows", "return",
        "self", "Self", "static", "struct", "subscript", "super", "switch", "throw", "throws",
        "true", "try", "typealias", "unowned", "var", "weak", "where", "while"
    });
    return words;
}

const QSet<QString> &swiftTypes()
{
    static const QSet<QString> words = makeWords({
        "Int", "Int8", "Int16", "Int32", "Int64", "UInt", "UInt32", "UInt64", "Float", "Double",
        "Bool", "String", "Character", "Array", "Dictionary", "Set", "Optional", "Result",
        "Void", "Any", "AnyObject", "Error"
    });
    return words;
}

const QSet<QString> &dartKeywords()
{
    static const QSet<QString> words = makeWords({
        "abstract", "as", "assert", "async", "await", "break", "case", "catch", "class", "const",
        "continue", "covariant", "default", "do", "dynamic", "else", "enum", "export", "extends",
        "extension", "external", "factory", "false", "final", "finally", "for", "Function", "get",
        "if", "implements", "import", "in", "is", "late", "library", "mixin", "new", "null", "on",
        "operator", "part", "required", "rethrow", "return", "set", "show", "static", "super",
        "switch", "sync", "this", "throw", "true", "try", "typedef", "var", "void", "while",
        "with", "yield"
    });
    return words;
}

const QSet<QString> &dartTypes()
{
    static const QSet<QString> words = makeWords({
        "int", "double", "num", "bool", "String", "List", "Map", "Set", "Iterable", "Future",
        "Stream", "Object", "Null", "Never"
    });
    return words;
}

const QSet<QString> &scalaKeywords()
{
    static const QSet<QString> words = makeWords({
        "abstract", "case", "catch", "class", "def", "do", "else", "enum", "export", "extends",
        "false", "final", "finally", "for", "forSome", "given", "if", "implicit", "import", "in",
        "inline", "lazy", "match", "new", "null", "object", "opaque", "open", "override",
        "package", "private", "protected", "return", "sealed", "super", "then", "this", "throw",
        "trait", "transparent", "true", "try", "type", "using", "val", "var", "while", "with",
        "yield", "end"
    });
    return words;
}

const QSet<QString> &scalaTypes()
{
    static const QSet<QString> words = makeWords({
        "Int", "Long", "Double", "Float", "Boolean", "Char", "String", "Unit", "Any", "Nothing",
        "AnyRef", "List", "Seq", "Set", "Map", "Option", "Either", "Future", "Array"
    });
    return words;
}

const QSet<QString> &rKeywords()
{
    static const QSet<QString> words = makeWords({
        "if", "else", "repeat", "while", "function", "for", "in", "next", "break", "return",
        "true", "false", "TRUE", "FALSE", "NULL", "NA", "NaN", "Inf", "library", "require"
    });
    return words;
}

const QSet<QString> &rTypes()
{
    static const QSet<QString> words = makeWords({
        "character", "numeric", "integer", "logical", "complex", "list", "data.frame", "vector",
        "matrix", "factor"
    });
    return words;
}

const QSet<QString> &powershellKeywords()
{
    static const QSet<QString> words = makeWords({
        "begin", "break", "catch", "class", "continue", "do", "else", "elseif", "end", "enum",
        "exit", "filter", "finally", "for", "foreach", "function", "if", "in", "param", "process",
        "return", "switch", "throw", "trap", "try", "until", "using", "while", "true", "false",
        "null"
    });
    return words;
}

const QSet<QString> &powershellTypes()
{
    static const QSet<QString> words = makeWords({
        "string", "int", "long", "bool", "double", "decimal", "object", "array", "hashtable",
        "void"
    });
    return words;
}

const QSet<QString> &dockerfileKeywords()
{
    static const QSet<QString> words = makeWords({
        "FROM", "RUN", "CMD", "LABEL", "MAINTAINER", "EXPOSE", "ENV", "ADD", "COPY", "ENTRYPOINT",
        "VOLUME", "USER", "WORKDIR", "ARG", "ONBUILD", "STOPSIGNAL", "HEALTHCHECK", "SHELL", "AS"
    });
    return words;
}

const QSet<QString> &makefileKeywords()
{
    static const QSet<QString> words = makeWords({
        "include", "-include", "define", "endef", "ifeq", "ifneq", "ifdef", "ifndef", "else",
        "endif", "export", "unexport", "override", "private", "undefine", "vpath"
    });
    return words;
}

const QSet<QString> &nginxKeywords()
{
    static const QSet<QString> words = makeWords({
        "events", "http", "server", "location", "upstream", "map", "geo", "types", "if", "return",
        "rewrite", "set", "proxy_pass", "fastcgi_pass", "uwsgi_pass", "scgi_pass", "grpc_pass",
        "include", "listen", "server_name", "root", "index", "try_files", "error_page", "add_header",
        "ssl_certificate", "ssl_certificate_key", "client_max_body_size", "gzip", "worker_processes",
        "worker_connections", "user", "pid", "error_log", "access_log", "sendfile",
        "keepalive_timeout"
    });
    return words;
}

const QSet<QString> &graphqlKeywords()
{
    static const QSet<QString> words = makeWords({
        "query", "mutation", "subscription", "fragment", "on", "type", "interface", "union", "enum",
        "input", "scalar", "schema", "extend", "directive", "implements", "true", "false", "null"
    });
    return words;
}

const QSet<QString> &protobufKeywords()
{
    static const QSet<QString> words = makeWords({
        "syntax", "package", "import", "option", "message", "enum", "service", "rpc", "returns",
        "repeated", "optional", "required", "oneof", "reserved", "extend", "map", "stream", "weak",
        "public"
    });
    return words;
}

const QSet<QString> &protobufTypes()
{
    static const QSet<QString> words = makeWords({
        "double", "float", "int32", "int64", "uint32", "uint64", "sint32", "sint64", "fixed32",
        "fixed64", "sfixed32", "sfixed64", "bool", "string", "bytes"
    });
    return words;
}

const QSet<QString> &terraformKeywords()
{
    static const QSet<QString> words = makeWords({
        "resource", "data", "variable", "output", "module", "provider", "terraform", "locals",
        "for", "in", "if", "else", "dynamic", "lifecycle", "count", "for_each", "depends_on",
        "true", "false", "null"
    });
    return words;
}

const QSet<QString> &terraformTypes()
{
    static const QSet<QString> words = makeWords({
        "string", "number", "bool", "list", "map", "object", "set", "tuple", "any"
    });
    return words;
}

const QSet<QString> &elixirKeywords()
{
    static const QSet<QString> words = makeWords({
        "defmodule", "def", "defp", "defmacro", "defstruct", "defprotocol", "defimpl", "defdelegate",
        "do", "end", "if", "else", "unless", "case", "cond", "with", "for", "fn", "when", "import",
        "alias", "use", "require", "true", "false", "nil", "and", "or", "not", "in", "raise", "try",
        "catch", "rescue", "after", "receive", "send"
    });
    return words;
}

const QSet<QString> &haskellKeywords()
{
    static const QSet<QString> words = makeWords({
        "module", "import", "qualified", "as", "hiding", "where", "data", "newtype", "type", "class",
        "instance", "deriving", "do", "let", "in", "if", "then", "else", "case", "of", "default",
        "family", "forall", "infix", "infixl", "infixr", "foreign"
    });
    return words;
}

const QSet<QString> &haskellTypes()
{
    static const QSet<QString> words = makeWords({
        "Int", "Integer", "Float", "Double", "Bool", "Char", "String", "Maybe", "Either", "IO",
        "Array", "List"
    });
    return words;
}

const QSet<QString> &zigKeywords()
{
    static const QSet<QString> words = makeWords({
        "const", "var", "fn", "struct", "enum", "union", "error", "pub", "if", "else", "switch",
        "while", "for", "return", "break", "continue", "defer", "errdefer", "try", "catch",
        "orelse", "and", "or", "null", "undefined", "true", "false", "comptime", "inline", "export",
        "extern", "test", "usingnamespace", "async", "await", "suspend", "resume", "nosuspend",
        "align", "linksection", "callconv"
    });
    return words;
}

const QSet<QString> &zigTypes()
{
    static const QSet<QString> words = makeWords({
        "i8", "i16", "i32", "i64", "i128", "u8", "u16", "u32", "u64", "u128", "usize", "isize",
        "f16", "f32", "f64", "f128", "bool", "void", "anyopaque", "type", "anyerror", "noreturn"
    });
    return words;
}

} // namespace

namespace LexerDetail {

LexerState lexCpp(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &cppKeywords();
    config.types = &cppTypes();
    config.preprocessor = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexRust(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &rustKeywords();
    config.types = &rustTypes();
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexGo(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &goKeywords();
    config.types = &goTypes();
    config.backtick = true;
    config.backtickRaw = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexJava(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &javaKeywords();
    config.types = &javaTypes();
    config.annotations = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexCSharp(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &csharpKeywords();
    config.types = &csharpTypes();
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexJavaScript(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &javascriptKeywords();
    config.types = &javascriptTypes();
    config.backtick = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexPhp(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &phpKeywords();
    config.types = &phpTypes();
    config.hashLineComment = true;
    config.dollarVariables = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexTypeScript(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &typescriptKeywords();
    config.types = &typescriptTypes();
    config.backtick = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexKotlin(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &kotlinKeywords();
    config.types = &kotlinTypes();
    config.annotations = true;
    config.backtick = true;
    config.backtickRaw = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexSwift(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &swiftKeywords();
    config.types = &swiftTypes();
    config.annotations = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexDart(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &dartKeywords();
    config.types = &dartTypes();
    config.annotations = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexScala(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &scalaKeywords();
    config.types = &scalaTypes();
    config.annotations = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexR(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &rKeywords();
    config.types = &rTypes();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexPowerShell(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &powershellKeywords();
    config.types = &powershellTypes();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.dollarVariables = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexDockerfile(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &dockerfileKeywords();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.dollarVariables = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexMakefile(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &makefileKeywords();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexNginx(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &nginxKeywords();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexGraphQL(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &graphqlKeywords();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexProtobuf(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &protobufKeywords();
    config.types = &protobufTypes();
    return lexCLike(line, state, tokens, config);
}

LexerState lexTerraform(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &terraformKeywords();
    config.types = &terraformTypes();
    config.slashLineComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = false;
    return lexCLike(line, state, tokens, config);
}

LexerState lexElixir(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &elixirKeywords();
    config.slashLineComment = false;
    config.blockComment = false;
    config.hashLineComment = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexHaskell(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &haskellKeywords();
    config.types = &haskellTypes();
    config.slashLineComment = false;
    config.blockComment = false;
    config.dashLineComment = true;
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

LexerState lexZig(const QString &line, const LexerState &state, QVector<Token> *tokens)
{
    CLikeConfig config;
    config.keywords = &zigKeywords();
    config.types = &zigTypes();
    config.capitalizedTypes = true;
    return lexCLike(line, state, tokens, config);
}

} // namespace LexerDetail
