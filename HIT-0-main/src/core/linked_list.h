#pragma once

#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace hospital::core {

template <typename T>
class LinkedList {
private:
    // 以下为链表节点结构
    // 支持双向遍历，也支持中间插入和删除
    struct Node {
        T value;
        Node* next = nullptr;
        Node* prev = nullptr;

        template <typename... Args>
        explicit Node(Args&&... args) : value(std::forward<Args>(args)...) {}
    };

public:
    class iterator {
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        iterator() = default;

        reference operator*() const {
            return node_->value;
        }

        pointer operator->() const {
            return &node_->value;
        }

        iterator& operator++() {
            if (node_ != nullptr) {
                node_ = node_->next;
            }
            return *this;
        }

        iterator operator++(int) {
            iterator copy(*this);
            ++(*this);
            return copy;
        }

        bool operator==(const iterator& other) const {
            return node_ == other.node_;
        }

        bool operator!=(const iterator& other) const {
            return !(*this == other);
        }

    private:
        friend class LinkedList<T>;
        friend class const_iterator;

        explicit iterator(Node* node) : node_(node) {}

        Node* node_ = nullptr;
    };

    class const_iterator {
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = const T*;
        using reference = const T&;

        const_iterator() = default;
        const_iterator(const iterator& other) : node_(other.node_) {}

        reference operator*() const {
            return node_->value;
        }

        pointer operator->() const {
            return &node_->value;
        }

        const_iterator& operator++() {
            if (node_ != nullptr) {
                node_ = node_->next;
            }
            return *this;
        }

        const_iterator operator++(int) {
            const_iterator copy(*this);
            ++(*this);
            return copy;
        }

        bool operator==(const const_iterator& other) const {
            return node_ == other.node_;
        }

        bool operator!=(const const_iterator& other) const {
            return !(*this == other);
        }

    private:
        friend class LinkedList<T>;

        explicit const_iterator(const Node* node) : node_(node) {}

        const Node* node_ = nullptr;
    };

    LinkedList() = default;

    LinkedList(std::initializer_list<T> values) {
        assign(values);
    }

    ~LinkedList() {
        Clear();
    }

    LinkedList(const LinkedList& other) {
        CopyFrom(other);
    }

    LinkedList& operator=(const LinkedList& other) {
        if (this != &other) {
            // 使用 copy-and-swap
            // 如果复制失败，原链表内容保持不变
            LinkedList copy(other);
            Swap(&copy);
        }
        return *this;
    }

    LinkedList(LinkedList&& other) noexcept {
        Swap(&other);
    }

    LinkedList& operator=(LinkedList&& other) noexcept {
        if (this != &other) {
            Clear();
            Swap(&other);
        }
        return *this;
    }

    LinkedList& operator=(std::initializer_list<T> values) {
        assign(values);
        return *this;
    }

    void PushBack(const T& value) {
        AppendNode(new Node(value));
    }

    void PushBack(T&& value) {
        AppendNode(new Node(std::move(value)));
    }

    void push_back(const T& value) {
        PushBack(value);
    }

    void push_back(T&& value) {
        PushBack(std::move(value));
    }

    void PushFront(const T& value) {
        PrependNode(new Node(value));
    }

    void PushFront(T&& value) {
        PrependNode(new Node(std::move(value)));
    }

    template <typename... Args>
    T& EmplaceBack(Args&&... args) {
        Node* node = new Node(std::forward<Args>(args)...);
        AppendNode(node);
        return node->value;
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        return EmplaceBack(std::forward<Args>(args)...);
    }

    template <typename... Args>
    iterator emplace(iterator pos, Args&&... args) {
        Node* node = new Node(std::forward<Args>(args)...);
        return iterator(InsertBefore(pos.node_, node));
    }

    iterator insert(iterator pos, const T& value) {
        return emplace(pos, value);
    }

    iterator insert(iterator pos, T&& value) {
        return emplace(pos, std::move(value));
    }

    bool Empty() const {
        return size_ == 0U;
    }

    bool empty() const {
        return Empty();
    }

    std::size_t Size() const {
        return size_;
    }

    std::size_t size() const {
        return Size();
    }

    void Clear() {
        Node* current = head_;
        while (current != nullptr) {
            Node* next = current->next;
            delete current;
            current = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
        size_ = 0U;
    }

    void clear() {
        Clear();
    }

    void reserve(std::size_t count) {
        (void)count;
    }

    template <typename InputIt>
    void assign(InputIt first, InputIt last) {
        Clear();
        for (; first != last; ++first) {
            PushBack(*first);
        }
    }

    void assign(std::initializer_list<T> values) {
        assign(values.begin(), values.end());
    }

    T& Front() {
        EnsureNotEmpty();
        return head_->value;
    }

    const T& Front() const {
        EnsureNotEmpty();
        return head_->value;
    }

    T& front() {
        return Front();
    }

    const T& front() const {
        return Front();
    }

    T& Back() {
        EnsureNotEmpty();
        return tail_->value;
    }

    const T& Back() const {
        EnsureNotEmpty();
        return tail_->value;
    }

    T& back() {
        return Back();
    }

    const T& back() const {
        return Back();
    }

    template <typename Predicate>
    T* FindIf(Predicate predicate) {
        for (Node* current = head_; current != nullptr; current = current->next) {
            if (predicate(current->value)) {
                return &current->value;
            }
        }
        return nullptr;
    }

    template <typename Predicate>
    const T* FindIf(Predicate predicate) const {
        for (const Node* current = head_; current != nullptr; current = current->next) {
            if (predicate(current->value)) {
                return &current->value;
            }
        }
        return nullptr;
    }

    template <typename Predicate>
    std::size_t RemoveIf(Predicate predicate) {
        std::size_t removed = 0U;
        Node* current = head_;
        while (current != nullptr) {
            Node* next = current->next;
            if (predicate(current->value)) {
                UnlinkNode(current);
                delete current;
                ++removed;
            }
            current = next;
        }
        return removed;
    }

    template <typename Predicate>
    std::size_t remove_if(Predicate predicate) {
        return RemoveIf(predicate);
    }

    template <typename Visitor>
    void ForEach(Visitor visitor) {
        for (Node* current = head_; current != nullptr; current = current->next) {
            visitor(current->value);
        }
    }

    template <typename Visitor>
    void ForEach(Visitor visitor) const {
        for (const Node* current = head_; current != nullptr; current = current->next) {
            visitor(current->value);
        }
    }

    iterator begin() {
        return iterator(head_);
    }

    iterator end() {
        return iterator(nullptr);
    }

    const_iterator begin() const {
        return const_iterator(head_);
    }

    const_iterator end() const {
        return const_iterator(nullptr);
    }

    const_iterator cbegin() const {
        return begin();
    }

    const_iterator cend() const {
        return end();
    }

    iterator erase(iterator pos) {
        if (pos.node_ == nullptr) {
            return end();
        }
        Node* next = pos.node_->next;
        UnlinkNode(pos.node_);
        delete pos.node_;
        return iterator(next);
    }

    iterator erase(iterator first, iterator last) {
        while (first != last) {
            first = erase(first);
        }
        return last;
    }

    T& operator[](std::size_t index) {
        return const_cast<T&>(static_cast<const LinkedList&>(*this)[index]);
    }

    const T& operator[](std::size_t index) const {
        const Node* node = NodeAt(index);
        if (node == nullptr) {
            throw std::out_of_range("LinkedList index out of range");
        }
        return node->value;
    }

private:
    void EnsureNotEmpty() const {
        if (Empty()) {
            throw std::out_of_range("LinkedList is empty");
        }
    }

    void AppendNode(Node* node) {
        node->next = nullptr;
        node->prev = tail_;
        if (tail_ != nullptr) {
            tail_->next = node;
        } else {
            head_ = node;
        }
        tail_ = node;
        ++size_;
    }

    void PrependNode(Node* node) {
        node->prev = nullptr;
        node->next = head_;
        if (head_ != nullptr) {
            head_->prev = node;
        } else {
            tail_ = node;
        }
        head_ = node;
        ++size_;
    }

    Node* InsertBefore(Node* position, Node* node) {
        if (position == nullptr) {
            AppendNode(node);
            return node;
        }
        node->next = position;
        node->prev = position->prev;
        if (position->prev != nullptr) {
            position->prev->next = node;
        } else {
            head_ = node;
        }
        position->prev = node;
        ++size_;
        return node;
    }

    void UnlinkNode(Node* node) {
        if (node->prev != nullptr) {
            node->prev->next = node->next;
        } else {
            head_ = node->next;
        }

        if (node->next != nullptr) {
            node->next->prev = node->prev;
        } else {
            tail_ = node->prev;
        }

        --size_;
    }

    const Node* NodeAt(std::size_t index) const {
        if (index >= size_) {
            return nullptr;
        }

        const Node* current = nullptr;
        if (index < size_ / 2U) {
            current = head_;
            for (std::size_t i = 0; i < index; ++i) {
                current = current->next;
            }
        } else {
            current = tail_;
            for (std::size_t i = size_ - 1U; i > index; --i) {
                current = current->prev;
            }
        }
        return current;
    }

    void CopyFrom(const LinkedList& other) {
        for (const T& value : other) {
            PushBack(value);
        }
    }

    void Swap(LinkedList* other) noexcept {
        using std::swap;
        swap(head_, other->head_);
        swap(tail_, other->tail_);
        swap(size_, other->size_);
    }

    Node* head_ = nullptr;
    Node* tail_ = nullptr;
    std::size_t size_ = 0U;
};

}  // namespace hospital::core
