#ifdef FILESYSTEM_NO_MAIN
#include "httplib.h"
#endif

#include <iostream>
#include <stdexcept>
#include <vector>
#include <sstream>
#include <string>
#include <algorithm>
#include <memory>
#include <chrono>
#include <cctype>
#include <iomanip>
#include <map>
#include <utility>
#include <limits>
#include <fstream>
#include <cstdio> // std::rename, std::remove
#include <mutex>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace std;

class Directory;

enum class ErrorType {
    INVALID_ARGUMENTS,
    COMMAND_NOT_FOUND,
    FILE_NOT_FOUND,
    ALREADY_EXISTS,
    PERMISSION_DENIED,
    INVALID_PATH
};

class FSException : public runtime_error {
private:
    ErrorType errorType;
public:
    FSException(ErrorType type, const string& message)
        : runtime_error(message), errorType(type) {}
    ErrorType getErrorType() const {
        return errorType;
    }
};

void validateNodeName(const string& nodeName) {
    if (nodeName.empty() || nodeName == "." || nodeName == ".." || nodeName.find('/') != string::npos) {
        throw FSException(ErrorType::INVALID_PATH, "Invalid node name: " + nodeName);
    }
}

class Node {
protected:
    string name;
    Directory* parent;
    chrono::system_clock::time_point Creation_time;
public:
    Node(const string& nodeName, Directory* parentDirectory = nullptr)
        : name(nodeName), parent(parentDirectory), Creation_time(chrono::system_clock::now()) {}

    virtual size_t getSize() const = 0;
    virtual bool isDirectory() const = 0;
    virtual void display(ostream&, int depth) const = 0;
    virtual unique_ptr<Node> clone() const = 0;
    virtual void serialize(ostream& out) const = 0;

    string getName() const { return name; }
    void setName(const string& newName) {
        validateNodeName(newName);
        name = newName;
    }
    Directory* getParent() const { return parent; }
    void setParent(Directory* prt) { parent = prt; }
    chrono::system_clock::time_point getCreationTime() const { return Creation_time; }

    friend ostream& operator<<(ostream& out, const Node& nd) {
        nd.display(out, 0);
        return out;
    }

    string getPath() const;

    virtual ~Node() = default;
};

class File : public Node {
private:
    string content;
public:
    File(const string& fileName, const string& initialContent = "", Directory* parentDirectory = nullptr)
        : Node(fileName, parentDirectory), content(initialContent) {}

    size_t getSize() const override { return content.size(); }
    bool isDirectory() const override { return false; }

    void display(ostream& out, int depth) const override {
        string space = "";
        for (int i = 0; i < depth; ++i) space += "  ";
        out << space << "File : " << name << "\n";
        out << space << "Size : " << getSize() << "\n";
        out << space << "Content : " << content << "\n";
    }

    void serialize(ostream& out) const override {
        out << "F " << name.size() << " " << content.size() << "\n";
        out.write(name.data(), static_cast<streamsize>(name.size()));
        out.write(content.data(), static_cast<streamsize>(content.size()));
        out << "\n";
    }

    const string& read() const { return content; }
    void write(const string& contnt) { content = contnt; }
    void append(const string& newContent) { content += newContent; }

    unique_ptr<Node> clone() const override { return make_unique<File>(*this); }
};

class Directory : public Node {
    vector<unique_ptr<Node>> children;
public:
    Directory(const string& directoryName, Directory* parentDirectory = nullptr)
        : Node(directoryName, parentDirectory) {}

    Directory(const Directory& other) : Node(other.name, other.parent) {
        for (const auto& child : other.children) {
            auto clonedChild = child->clone();
            clonedChild->setParent(this);
            children.push_back(move(clonedChild));
        }
    }

    Directory& operator=(const Directory&) = delete;

    size_t getSize() const override {
        size_t total = 0;
        for (const auto& child : children) total += child->getSize();
        return total;
    }

    bool isDirectory() const override { return true; }

    unique_ptr<Node> clone() const override {
        auto newDirectory = make_unique<Directory>(name, parent);
        for (const auto& child : children) {
            auto clonedChild = child->clone();
            clonedChild->setParent(newDirectory.get());
            newDirectory->children.push_back(move(clonedChild));
        }
        return newDirectory;
    }

    Node* find(const string& targetName) const {
        for (const auto& child : children) {
            if (child->getName() == targetName) return child.get();
        }
        return nullptr;
    }

    Directory& operator+=(unique_ptr<Node>&& child) {
        if (child == nullptr) throw FSException(ErrorType::INVALID_PATH, "Cannot add null child");
        validateNodeName(child->getName());
        if (find(child->getName()) != nullptr) {
            throw FSException(ErrorType::ALREADY_EXISTS, "Name already exists: " + child->getName());
        }
        child->setParent(this);
        children.push_back(move(child));
        return (*this);
    }

    Node* operator[](const string& targetName) {
        Node* result = find(targetName);
        if (result == nullptr) throw FSException(ErrorType::FILE_NOT_FOUND, "Child not found: " + targetName);
        return result;
    }

    bool remove(const string& targetName) {
        for (auto it = children.begin(); it != children.end(); ++it) {
            if ((*it)->getName() == targetName) {
                children.erase(it);
                return true;
            }
        }
        return false;
    }

    void reserveChildSlot() { children.reserve(children.size() + 1); }

    unique_ptr<Node> extract(const string& targetName) {
        for (auto it = children.begin(); it != children.end(); ++it) {
            if ((*it)->getName() == targetName) {
                unique_ptr<Node> extracted = move(*it);
                children.erase(it);
                extracted->setParent(nullptr);
                return extracted;
            }
        }
        return nullptr;
    }

    void display(ostream& out, int depth) const override {
        for (int i = 0; i < depth; ++i) out << "  ";
        out << name << "/\n";
        for (const auto& child : children) child->display(out, depth + 1);
    }

    void serializeChildren(ostream& out) const {
        for (const auto& child : children) child->serialize(out);
    }

    void serialize(ostream& out) const override {
        out << "D " << name.size() << "\n";
        out.write(name.data(), static_cast<streamsize>(name.size()));
        out << "\n";
        serializeChildren(out);
        out << "E\n";
    }

    void list(ostream& out) const {
        vector<string> childNames;
        childNames.reserve(children.size());
        for (const auto& child : children) {
            childNames.push_back(child->getName() + (child->isDirectory() ? "/" : ""));
        }
        sort(childNames.begin(), childNames.end());
        for (const auto& childName : childNames) out << childName << "\n";
    }

    void tree(ostream& out, const string& prefix = "") const {
        vector<Node*> sortedChildren;
        sortedChildren.reserve(children.size());
        for (const auto& child : children) sortedChildren.push_back(child.get());
        sort(sortedChildren.begin(), sortedChildren.end(), [](const Node* left, const Node* right) {
            string leftName = left->getName() + (left->isDirectory() ? "/" : "");
            string rightName = right->getName() + (right->isDirectory() ? "/" : "");
            return leftName < rightName;
        });
        for (size_t i = 0; i < sortedChildren.size(); ++i) {
            Node* child = sortedChildren[i];
            bool last = (i + 1 == sortedChildren.size());
            out << prefix << (last ? "└── " : "├── ") << child->getName();
            if (child->isDirectory()) {
                out << "/\n";
                Directory* directory = dynamic_cast<Directory*>(child);
                directory->tree(out, prefix + (last ? "    " : "│   "));
            } else {
                out << "\n";
            }
        }
    }

    void findByName(const string& targetName, vector<Node*>& result) const {
        for (const auto& child : children) {
            if (child->getName() == targetName) result.push_back(child.get());
            if (child->isDirectory()) {
                dynamic_cast<Directory*>(child.get())->findByName(targetName, result);
            }
        }
    }

    void findFilesByName(const string& targetName, vector<Node*>& result) const {
        for (const auto& child : children) {
            if (child->getName() == targetName && !child->isDirectory()) result.push_back(child.get());
            if (child->isDirectory()) {
                dynamic_cast<Directory*>(child.get())->findFilesByName(targetName, result);
            }
        }
    }

    void findByExtension(const string& extension, size_t minSize, vector<Node*>& result) const {
        string normalizedExtension = extension;
        if (!normalizedExtension.empty() && normalizedExtension.front() != '.') {
            normalizedExtension.insert(normalizedExtension.begin(), '.');
        }
        for (const auto& child : children) {
            if (!child->isDirectory()) {
                string childName = child->getName();
                size_t dot = childName.find_last_of('.');
                if (dot != string::npos && childName.substr(dot) == normalizedExtension && child->getSize() >= minSize) {
                    result.push_back(child.get());
                }
            } else {
                dynamic_cast<Directory*>(child.get())->findByExtension(extension, minSize, result);
            }
        }
    }
};

string Node::getPath() const {
    if (parent == nullptr) return "/";
    string parentPath = parent->getPath();
    return parentPath == "/" ? parentPath + name : parentPath + "/" + name;
}

class FileSystem {
private:
    unique_ptr<Directory> root = make_unique<Directory>("");
    Directory* current_ptr = root.get();

    static constexpr const char* DATA_HEADER = "MINIOS 1";
    static constexpr size_t MAX_FIELD_SIZE = 64u * 1024u * 1024u;
    static constexpr int MAX_DEPTH = 256;

    vector<string> pathBreakdown(const string& path) const {
        stringstream ss(path);
        vector<string> result;
        string part;
        while (getline(ss, part, '/')) {
            if (!part.empty()) result.push_back(part);
        }
        return result;
    }

    static FSException corrupt(const string& why) {
        return FSException(ErrorType::INVALID_PATH, "Corrupt data file: " + why);
    }

    static string readExact(istream& in, size_t count) {
        if (count > MAX_FIELD_SIZE) throw corrupt("field too large");
        string buffer(count, '\0');
        in.read(&buffer[0], static_cast<streamsize>(count));
        if (static_cast<size_t>(in.gcount()) != count) throw corrupt("file ended unexpectedly");
        return buffer;
    }

    static void expectNewline(istream& in) {
        if (in.get() != '\n') throw corrupt("missing line break");
    }

    static void loadChildren(istream& in, Directory& dir, int depth) {
        string line;
        while (getline(in, line)) {
            if (line == "E") {
                if (depth == 0) throw corrupt("unexpected end-of-directory marker");
                return;
            }
            if (line == "END") {
                if (depth != 0) throw corrupt("file ended inside a directory");
                return;
            }
            istringstream header(line);
            char kind = 0;
            header >> kind;
            if (kind == 'F') {
                size_t nameLength = 0, contentLength = 0;
                if (!(header >> nameLength >> contentLength)) throw corrupt("bad file record");
                string fileName = readExact(in, nameLength);
                string fileContent = readExact(in, contentLength);
                expectNewline(in);
                dir += make_unique<File>(fileName, fileContent);
            } else if (kind == 'D') {
                size_t nameLength = 0;
                if (!(header >> nameLength)) throw corrupt("bad directory record");
                if (depth >= MAX_DEPTH) throw corrupt("directories nested too deeply");
                string directoryName = readExact(in, nameLength);
                expectNewline(in);
                auto subDirectory = make_unique<Directory>(directoryName);
                Directory* subDirectoryPtr = subDirectory.get();
                dir += move(subDirectory);
                loadChildren(in, *subDirectoryPtr, depth + 1);
            } else {
                throw corrupt("unknown record");
            }
        }
        throw corrupt("file ended unexpectedly");
    }

public:
    FileSystem() = default;
    FileSystem(const FileSystem&) = delete;
    FileSystem& operator=(const FileSystem&) = delete;

    Node* resolvePath(const string& path) {
        bool isAbsolute = !path.empty() && path[0] == '/';
        vector<string> PATH = pathBreakdown(path);
        Node* curr_node = isAbsolute ? root.get() : current_ptr;
        for (const auto& curr : PATH) {
            if (!curr_node->isDirectory()) throw FSException(ErrorType::INVALID_PATH, "Not a directory");
            if (curr == ".") continue;
            if (curr == "..") {
                if (curr_node->getParent() != nullptr) curr_node = curr_node->getParent();
                continue;
            }
            Directory* curr_directory = dynamic_cast<Directory*>(curr_node);
            curr_node = curr_directory->find(curr);
            if (curr_node == nullptr) throw FSException(ErrorType::INVALID_PATH, "Path not found: " + path);
        }
        return curr_node;
    }

    bool isInside(Directory* source, Directory* destination) const {
        Directory* current = destination;
        while (current != nullptr) {
            if (current == source) return true;
            current = current->getParent();
        }
        return false;
    }

    File* resolveFile(const string& path) {
        Node* target = resolvePath(path);
        if (target->isDirectory()) throw FSException(ErrorType::INVALID_PATH, "Is a directory");
        return dynamic_cast<File*>(target);
    }

    void changeDirectory(const string& path) {
        Node* target = resolvePath(path);
        if (!target->isDirectory()) throw FSException(ErrorType::INVALID_PATH, "Cannot change directory: target is a file");
        current_ptr = dynamic_cast<Directory*>(target);
    }

    string getCurrentPath() const { return current_ptr->getPath(); }
    Directory& getRoot() { return *root; }

    pair<Directory*, string> resolveParentAndName(const string& PATH) {
        string path = PATH;
        string name = "";
        if (path.empty()) throw FSException(ErrorType::INVALID_PATH, "Invalid name");
        int i = static_cast<int>(path.size()) - 1;
        while (i >= 0 && path[i] != '/') {
            name += path[i];
            i--;
        }
        reverse(name.begin(), name.end());
        validateNodeName(name);
        path.resize(i + 1);
        Node* target = resolvePath(path);
        if (!target->isDirectory()) throw FSException(ErrorType::INVALID_PATH, "Parent path is not a directory");
        return {dynamic_cast<Directory*>(target), name};
    }

    pair<Directory*, string> resolveDestination(const string& destination, const string& sourceName) {
        try {
            Node* target = resolvePath(destination);
            if (target->isDirectory()) return {dynamic_cast<Directory*>(target), sourceName};
        } catch (const FSException&) {}
        return resolveParentAndName(destination);
    }

    void copyPath(const string& sourcePath, const string& destinationPath, bool recursive) {
        Node* source = resolvePath(sourcePath);
        if (source->getParent() == nullptr) throw FSException(ErrorType::INVALID_PATH, "Cannot copy root directory");
        if (source->isDirectory() && !recursive) throw FSException(ErrorType::INVALID_PATH, "Directory copy requires -r");

        auto sourceDestination = resolveDestination(destinationPath, source->getName());
        Directory* destinationParent = sourceDestination.first;
        const string& destinationName = sourceDestination.second;

        if (source->isDirectory()) {
            if (isInside(dynamic_cast<Directory*>(source), destinationParent)) {
                throw FSException(ErrorType::INVALID_PATH, "Cannot copy a directory into itself");
            }
        }
        if (destinationParent->find(destinationName) != nullptr) {
            throw FSException(ErrorType::ALREADY_EXISTS, "Destination already exists: " + destinationName);
        }
        auto copiedNode = source->clone();
        copiedNode->setName(destinationName);
        (*destinationParent) += move(copiedNode);
    }

    void movePath(const string& sourcePath, const string& destinationPath) {
        Node* source = resolvePath(sourcePath);
        if (source->getParent() == nullptr) throw FSException(ErrorType::INVALID_PATH, "Cannot move root directory");
        try {
            if (resolvePath(destinationPath) == source) return;
        } catch (const FSException&) {}

        Directory* sourceParent = source->getParent();
        string sourceName = source->getName();
        auto sourceDestination = resolveDestination(destinationPath, sourceName);
        Directory* destinationParent = sourceDestination.first;
        string destinationName = sourceDestination.second;

        if (sourceParent == destinationParent && sourceName == destinationName) return;

        if (source->isDirectory()) {
            if (isInside(dynamic_cast<Directory*>(source), destinationParent)) {
                throw FSException(ErrorType::INVALID_PATH, "Cannot move a directory into itself");
            }
        }
        if (destinationParent->find(destinationName) != nullptr) {
            throw FSException(ErrorType::ALREADY_EXISTS, "Destination already exists: " + destinationName);
        }
        validateNodeName(destinationName);

        destinationParent->reserveChildSlot();
        sourceParent->reserveChildSlot();

        unique_ptr<Node> movedNode = sourceParent->extract(sourceName);
        try {
            movedNode->setName(destinationName);
            (*destinationParent) += move(movedNode);
        } catch (...) {
            if (!movedNode) movedNode = destinationParent->extract(destinationName);
            if (movedNode) {
                movedNode->setName(sourceName);
                (*sourceParent) += move(movedNode);
            }
            throw;
        }
    }

    void removePath(const string& path, bool recursive) {
        Node* target = resolvePath(path);
        if (target == root.get()) throw FSException(ErrorType::PERMISSION_DENIED, "Cannot remove root directory");
        Directory* parentDirectory = target->getParent();
        if (target->isDirectory()) {
            if (!recursive) throw FSException(ErrorType::INVALID_PATH, "Cannot remove a directory without -r");
            if (isInside(dynamic_cast<Directory*>(target), current_ptr)) {
                throw FSException(ErrorType::PERMISSION_DENIED, "Cannot remove the current directory or one of its ancestors");
            }
        }
        if (!parentDirectory->remove(target->getName())) {
            throw FSException(ErrorType::FILE_NOT_FOUND, "Path not found: " + path);
        }
    }

    void renamePath(const string& oldPath, const string& newName) {
        validateNodeName(newName);
        auto sourceInfo = resolveParentAndName(oldPath);
        Node* source = sourceInfo.first->find(sourceInfo.second);
        if (source == nullptr) throw FSException(ErrorType::INVALID_PATH, "Path not found: " + oldPath);
        Node* duplicate = sourceInfo.first->find(newName);
        if (duplicate != nullptr && duplicate != source) {
            throw FSException(ErrorType::ALREADY_EXISTS, "Name already exists: " + newName);
        }
        source->setName(newName);
    }

    void saveToFile(const string& diskPath) const {
        const string tempPath = diskPath + ".tmp";
        {
            ofstream out(tempPath, ios::binary | ios::trunc);
            if (!out) throw FSException(ErrorType::PERMISSION_DENIED, "Cannot write data file: " + diskPath);
            out << DATA_HEADER << "\n";
            root->serializeChildren(out);
            out << "END\n";
            out.flush();
            if (!out) {
                out.close();
                remove(tempPath.c_str());
                throw FSException(ErrorType::PERMISSION_DENIED, "Failed while writing: " + diskPath);
            }
        }
        remove(diskPath.c_str()); // Remove old file so the rename can succeed
        if (rename(tempPath.c_str(), diskPath.c_str()) != 0) {
            remove(tempPath.c_str());
            throw FSException(ErrorType::PERMISSION_DENIED, "Cannot write data file: " + diskPath);
        }
    }

    void loadFromFile(const string& diskPath) {
        ifstream in(diskPath, ios::binary);
        if (!in) throw FSException(ErrorType::FILE_NOT_FOUND, "Cannot open data file: " + diskPath);
        string header;
        getline(in, header);
        if (header != DATA_HEADER) throw corrupt("unrecognised header");
        auto newRoot = make_unique<Directory>("");
        loadChildren(in, *newRoot, 0);
        root = move(newRoot);
        current_ptr = root.get();
    }
};

class Command {
public:
    virtual string execute(const vector<string>& args, FileSystem& fs) = 0;
    virtual string name() const = 0;
    virtual string help() const = 0;
    virtual ~Command() = default;
};

class PwdCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 0) throw FSException(ErrorType::INVALID_ARGUMENTS, "pwd does not accept arguments");
        return fs.getCurrentPath();
    }
    string name() const override { return "pwd"; }
    string help() const override { return "Print current working directory"; }
};

class LsCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() > 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "ls accepts at most one argument");
        string path = args.empty() ? fs.getCurrentPath() : args[0];
        Node* target = fs.resolvePath(path);
        if (!target->isDirectory()) throw FSException(ErrorType::INVALID_PATH, "ls: target is not a directory");
        ostringstream output;
        dynamic_cast<Directory*>(target)->list(output);
        return output.str();
    }
    string name() const override { return "ls"; }
    string help() const override { return "List the contents of a directory"; }
};

class CdCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "cd requires exactly one argument");
        fs.changeDirectory(args[0]);
        return "";
    }
    string name() const override { return "cd"; }
    string help() const override { return "Change the current directory"; }
};

class MkdirCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "mkdir requires exactly one argument");
        auto get = fs.resolveParentAndName(args[0]);
        (*get.first) += make_unique<Directory>(get.second);
        return "";
    }
    string name() const override { return "mkdir"; }
    string help() const override { return "Create a new directory"; }
};

class TouchCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "touch requires exactly one argument");
        auto target = fs.resolveParentAndName(args[0]);
        if (target.first->find(target.second) == nullptr) {
            (*target.first) += make_unique<File>(target.second);
        }
        return "";
    }
    string name() const override { return "touch"; }
    string help() const override { return "Create an empty file if it does not exist"; }
};

class CatCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "cat requires exactly one argument");
        return fs.resolveFile(args[0])->read();
    }
    string name() const override { return "cat"; }
    string help() const override { return "Print the content of a file"; }
};

class WriteCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.empty() || args.size() > 2) {
            throw FSException(ErrorType::INVALID_ARGUMENTS, "write requires a file path and optional content");
        }
        fs.resolveFile(args[0])->write(args.size() == 1 ? "" : args[1]);
        return "";
    }
    string name() const override { return "write"; }
    string help() const override { return "Overwrite the content of a file"; }
};

class AppendCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 2) throw FSException(ErrorType::INVALID_ARGUMENTS, "append requires a file path and content");
        fs.resolveFile(args[0])->append(args[1]);
        return "";
    }
    string name() const override { return "append"; }
    string help() const override { return "Add data to the end of an existing file"; }
};

class RmCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() == 1 && args[0] != "-r") fs.removePath(args[0], false);
        else if (args.size() == 2 && args[0] == "-r") fs.removePath(args[1], true);
        else throw FSException(ErrorType::INVALID_ARGUMENTS, "Usage: rm <path> | rm -r <directory>");
        return "";
    }
    string name() const override { return "rm"; }
    string help() const override { return "Delete a file, or a directory with -r"; }
};

class TreeCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() > 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "tree accepts at most one path");
        Node* target = fs.resolvePath(args.empty() ? fs.getCurrentPath() : args[0]);
        ostringstream output;
        if (target->isDirectory()) {
            output << (target->getPath() == "/" ? "/" : target->getName() + "/") << "\n";
            dynamic_cast<Directory*>(target)->tree(output);
        } else {
            output << target->getName() << "\n";
        }
        return output.str();
    }
    string name() const override { return "tree"; }
    string help() const override { return "Display directory structure"; }
};

class DuCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() > 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "du accepts at most one path");
        return to_string(fs.resolvePath(args.empty() ? fs.getCurrentPath() : args[0])->getSize()) + " bytes";
    }
    string name() const override { return "du"; }
    string help() const override { return "Display size of a file or directory"; }
};

class RenameCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 2) throw FSException(ErrorType::INVALID_ARGUMENTS, "rename requires old path and new name");
        fs.renamePath(args[0], args[1]);
        return "";
    }
    string name() const override { return "rename"; }
    string help() const override { return "Rename a file or directory in the same parent"; }
};

class CpCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() == 2) fs.copyPath(args[0], args[1], false);
        else if (args.size() == 3 && args[0] == "-r") fs.copyPath(args[1], args[2], true);
        else throw FSException(ErrorType::INVALID_ARGUMENTS, "Usage: cp <src> <dest> or cp -r <src> <dest>");
        return "";
    }
    string name() const override { return "cp"; }
    string help() const override { return "Copy a file or directory"; }
};

class MvCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 2) throw FSException(ErrorType::INVALID_ARGUMENTS, "mv requires source and destination");
        fs.movePath(args[0], args[1]);
        return "";
    }
    string name() const override { return "mv"; }
    string help() const override { return "Move or rename a file or directory"; }
};

class FindCommand : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        vector<Node*> results;
        Directory* root = &fs.getRoot();
        if (args.size() == 1) root->findByName(args[0], results);
        else if (args.size() == 3 && args[0] == "-type" && args[1] == "f") root->findFilesByName(args[2], results);
        else if ((args.size() == 2 || args.size() == 3) && args[0] == "-ext") {
            size_t minimumSize = 0;
            if (args.size() == 3) {
                try {
                    size_t used = 0;
                    unsigned long long parsed = stoull(args[2], &used);
                    if (used != args[2].size()) throw invalid_argument("");
                    minimumSize = static_cast<size_t>(parsed);
                } catch (...) {
                    throw FSException(ErrorType::INVALID_ARGUMENTS, "Minimum size must be a non-negative integer");
                }
            }
            root->findByExtension(args[1], minimumSize, results);
        } else {
            throw FSException(ErrorType::INVALID_ARGUMENTS, "Usage: find <name> | find -type f <name> | find -ext <extension> [minSize]");
        }
        ostringstream output;
        for (Node* node : results) output << node->getPath() << '\n';
        return output.str();
    }
    string name() const override { return "find"; }
    string help() const override { return "Search the filesystem from root by name or file extension"; }
};


// question
class showTime : public Command {
public:
    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() != 1)
            throw FSException(
                ErrorType::INVALID_ARGUMENTS,
                "st requires exactly one argument"
            );

        Node* ptr = fs.resolvePath(args[0]);

        time_t t = chrono::system_clock::to_time_t(
            ptr->getCreationTime()
        );

        return string(ctime(&t));
    }

    string name() const override { return "st"; }

    string help() const override {
        return "Show creation time";
    }
};
//

class SaveCommand : public Command {
private:
    string defaultPath;
    bool allowCustomPath;
public:
    SaveCommand(const string& dataFile, bool customPathAllowed)
        : defaultPath(dataFile), allowCustomPath(customPathAllowed) {}

    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() > 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "Usage: save [data-file]");
        if (!args.empty() && !allowCustomPath) throw FSException(ErrorType::PERMISSION_DENIED, "save: custom file names disabled");
        string path = args.empty() ? defaultPath : args[0];
        fs.saveToFile(path);
        return "Saved to " + path;
    }
    string name() const override { return "save"; }
    string help() const override { return "Save the whole filesystem to a data file"; }
};

class LoadCommand : public Command {
private:
    string defaultPath;
    bool allowCustomPath;
public:
    LoadCommand(const string& dataFile, bool customPathAllowed)
        : defaultPath(dataFile), allowCustomPath(customPathAllowed) {}

    string execute(const vector<string>& args, FileSystem& fs) override {
        if (args.size() > 1) throw FSException(ErrorType::INVALID_ARGUMENTS, "Usage: load [data-file]");
        if (!args.empty() && !allowCustomPath) throw FSException(ErrorType::PERMISSION_DENIED, "load: custom file names disabled");
        string path = args.empty() ? defaultPath : args[0];
        fs.loadFromFile(path);
        return "Loaded from " + path;
    }
    string name() const override { return "load"; }
    string help() const override { return "Replace the filesystem with the one in a data file"; }
};

class Shell {
private:
    FileSystem fs;
    map<string, unique_ptr<Command>> commands;
    bool clearRequested = false;
    string dataFile;

    void registerCommand(unique_ptr<Command> command) {
        commands[command->name()] = move(command);
    }

    vector<string> tokenize(const string& line) const {
        vector<string> token;
        string curr = "";
        bool inQuotes = false;
        bool tokenStarted = false;
        for (const auto& ch : line) {
            if (ch == '"') {
                inQuotes = !inQuotes;
                tokenStarted = true;
                continue;
            }
            if (isspace(static_cast<unsigned char>(ch)) && !inQuotes) {
                if (tokenStarted) {
                    token.push_back(curr);
                    curr.clear();
                    tokenStarted = false;
                }
            } else {
                curr += ch;
                tokenStarted = true;
            }
        }
        if (inQuotes) throw FSException(ErrorType::INVALID_ARGUMENTS, "Unterminated quote");
        if (tokenStarted) token.push_back(curr);
        return token;
    }

public:
    explicit Shell(const string& dataFileName = "minios.dat", bool allowCustomDiskPaths = true)
        : dataFile(dataFileName) {
        registerCommand(make_unique<PwdCommand>());
        registerCommand(make_unique<LsCommand>());
        registerCommand(make_unique<CdCommand>());
        registerCommand(make_unique<MkdirCommand>());
        registerCommand(make_unique<TouchCommand>());
        registerCommand(make_unique<CatCommand>());
        registerCommand(make_unique<WriteCommand>());
        registerCommand(make_unique<AppendCommand>());
        registerCommand(make_unique<RmCommand>());
        registerCommand(make_unique<TreeCommand>());
        registerCommand(make_unique<DuCommand>());
        registerCommand(make_unique<RenameCommand>());
        registerCommand(make_unique<CpCommand>());
        registerCommand(make_unique<MvCommand>());
        registerCommand(make_unique<FindCommand>());
        registerCommand(make_unique<showTime>());
        registerCommand(make_unique<SaveCommand>(dataFile, allowCustomDiskPaths));
        registerCommand(make_unique<LoadCommand>(dataFile, allowCustomDiskPaths));
    }

    string loadOnStartup() {
        ifstream f(dataFile.c_str());
        if (!f.good()) {
            return "";
        }
        f.close();
        try {
            fs.loadFromFile(dataFile);
            return "";
        } catch (const FSException& e) {
            return "Warning: could not load " + dataFile + " (" + e.what() + "). Starting with an empty filesystem.";
        }
    }

    void autoSave() {
        try { fs.saveToFile(dataFile); } catch (...) {}
    }

    string run(const string& line) {
        clearRequested = false;
        try {
            vector<string> tokens = tokenize(line);
            if (tokens.empty()) return "";
            string command = tokens[0];
            if (command == "help") {
                ostringstream output;
                output << "Available commands:\n\n";
                output << left << setw(12) << "help" << " - Display available commands\n";
                output << left << setw(12) << "exit" << " - Exit the shell\n";
                output << left << setw(12) << "clear" << " - Clear the terminal output\n";
                for (const auto& it : commands) {
                    output << left << setw(12) << it.first << " - " << it.second->help() << '\n';
                }
                return output.str();
            }
            vector<string> args(tokens.begin() + 1, tokens.end());
            if (command == "clear") {
                if (!args.empty()) throw FSException(ErrorType::INVALID_ARGUMENTS, "clear does not accept arguments");
                clearRequested = true;
                return "";
            }
            auto it = commands.find(command);
            if (it == commands.end()) throw FSException(ErrorType::COMMAND_NOT_FOUND, command + ": command not found");
            return it->second->execute(args, fs);
        } catch (const FSException& e) {
            return "Error: " + string(e.what());
        } catch (const exception& e) {
            return "Internal error: " + string(e.what());
        }
    }

    bool consumeClearRequest() {
        bool requested = clearRequested;
        clearRequested = false;
        return requested;
    }

    string getPrompt() const {
        return "user@mini-os:" + fs.getCurrentPath() + "$ ";
    }
};

// Escapes text so it can be placed inside a JSON string
static string jsonEscape(const string& text) {
    string escaped;
    escaped.reserve(text.size() + 16);
    for (unsigned char ch : text) {
        switch (ch) {
            case '"':  escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buffer[8];
                    snprintf(buffer, sizeof(buffer), "\\u%04x", ch);
                    escaped += buffer;
                } else {
                    escaped += static_cast<char>(ch);
                }
        }
    }
    return escaped;
}

// -------------------------------------------------------------
// MACRO TOGGLE FOR SERVER OR CLI MODE
// -------------------------------------------------------------
#ifndef FILESYSTEM_NO_MAIN

// --- CLI MODE (Terminal) ---
int main(int argc, char* argv[]) {
    string dataFile = (argc > 1) ? argv[1] : "minios.dat";
    Shell s(dataFile);
    string startupWarning = s.loadOnStartup();
    if (!startupWarning.empty()) cout << startupWarning << '\n';

    string line;
#ifdef _WIN32
    bool interactive = _isatty(_fileno(stdin));
#else
    bool interactive = isatty(fileno(stdin));
#endif

    while (true) {
        if (interactive) cout << s.getPrompt();
        if (!getline(cin, line)) break;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "exit") break;

        string output = s.run(line);
        if (s.consumeClearRequest() && interactive) cout << "\033[2J\033[H";
        if (!output.empty()) {
            while (!output.empty() && output.back() == '\n') output.pop_back();
            if (!output.empty()) cout << output << '\n';
        }
    }
    if (interactive) s.autoSave();
    return 0;
}

#else

// --- WEB SERVER MODE (httplib) ---
int main(int argc, char* argv[]) {
    string dataFile = (argc > 1) ? argv[1] : "minios.dat";
    int port = (argc > 2) ? stoi(argv[2]) : 8080;

    Shell shell(dataFile, false);
    string startupWarning = shell.loadOnStartup();
    if (!startupWarning.empty()) cerr << startupWarning << '\n';

    mutex shellMutex;
    httplib::Server server;

    if (!server.set_mount_point("/", "./web")) {
        cerr << "Error: ./web folder not found. Run the server from the MiniOS folder.\n";
        return 1;
    }

    server.Post("/api/run", [&](const httplib::Request& request, httplib::Response& response) {
        lock_guard<mutex> lock(shellMutex);
        string output = shell.run(request.body);
        bool clearScreen = shell.consumeClearRequest();
        bool isError = output.rfind("Error: ", 0) == 0 || output.rfind("Internal error: ", 0) == 0;
        shell.autoSave();

        string json = "{\"output\":\"" + jsonEscape(output) + "\""
                    + ",\"prompt\":\"" + jsonEscape(shell.getPrompt()) + "\""
                    + ",\"error\":" + (isError ? "true" : "false")
                    + ",\"clear\":" + (clearScreen ? "true" : "false") + "}";
        response.set_content(json, "application/json; charset=utf-8");
    });

    cout << "MiniOS web terminal: http://localhost:" << port << "\n"
         << "Data file: " << dataFile << " (Ctrl+C to stop)\n";

    if (!server.listen("127.0.0.1", port)) {
        cerr << "Error: could not start server on port " << port << " (already in use?)\n";
        return 1;
    }
    return 0;
}

#endif

// Build (CLI):    g++ -std=c++17 unified.cpp -o minios
// Build (Server): C:\mingw64\bin\g++ -static -std=c++17 unified.cpp -o unified_server.exe -lws2_32 -DFILESYSTEM_NO_MAIN -D_WIN32_WINNT=0x0A00
