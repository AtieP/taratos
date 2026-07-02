/*
 *    Copyright (C) 2026  Daniel Paziyski
 *
 *    This program is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    This program is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License along
 *    with this program; if not, see <https://www.gnu.org/licenses/>.
 */


#pragma once


#include <lib/atomic.h>
#include <lib/barrier.h>


struct dlist_node {
        struct dlist_node *next, *prev;
};

#define dlist_entry(var, type, member) \
        ((type *) ((void *) var - offsetof(type, member)))


static inline void
dlist_init(struct dlist_node *node)
{
        node->next = node;
        node->prev = node;
}


static inline void
dlist_add_head(struct dlist_node *head, struct dlist_node *node)
{
        node->next = head->next;
        node->prev = head;

        compiler_barrier();

        head->next->prev = node;
        head->next = node;
}


static inline void
dlist_add_tail(struct dlist_node *head, struct dlist_node *node)
{
        node->next = head;
        node->prev = head->prev;

        compiler_barrier();

        head->prev->next = node;
        head->prev = node;
}


static inline void
dlist_del(struct dlist_node *node)
{
        node->prev->next = node->next;
        node->next->prev = node->prev;

        compiler_barrier();

        node->next = nullptr;
        node->prev = nullptr;
}


static inline bool
dlist_empty(struct dlist_node *node)
{
        return node->prev == node->next && node->next == node;
}


static inline void
dlist_splice(struct dlist_node *dst, struct dlist_node *src)
{
        if (!dlist_empty(src)) {
                dst->prev->next = src->next;
                src->next->prev = dst->prev;

                src->prev->next = dst;
                dst->prev = src->prev;
        
                dlist_init(src);
        }
}


#define for_each_dlist_entry(head, entry) \
        for (struct dlist_node *entry = (head)->next; entry != (head); entry = entry->next)


/* Use this if an entry could be deleted from the linked list */
#define for_each_dlist_entry_safe(head, entry)                          \
        for (struct dlist_node *entry = (head)->next,                   \
             *next = entry->next;                                       \
             entry != head;                                             \
             entry = next, next = entry->next                           \
        )


struct slist_node {
        struct slist_node *next;
};


#define slist_entry(var, type, member) \
        ((type *) ((void *) var - offsetof(type, member)))


static inline void
slist_init(struct slist_node *node)
{
        node->next = nullptr;
}


static inline void
slist_init_head(struct slist_node **head)
{
        *head = nullptr;
}


/* Append a singly linked list entry to the head. */
static inline void
slist_add_head(struct slist_node **head, struct slist_node *node)
{
        node->next = *head;
        *head = node;
}


/* Append a singly linked list entry to the tail. */
static inline void
slist_add_tail(struct slist_node **head, struct slist_node *node)
{
        while (*head) {
                head = &(*head)->next;
        }

        *head = node;
}


/*
 * Append a singly linked list entry to the head. This is done in a purely
 * atomic fashion.
 */
static inline void
slist_add_head_atomic(struct slist_node **head, struct slist_node *node)
{
        node->next = *head;
        while (!atomic_compare_exchange_strong(head, &node->next, node,
                memory_order_release, memory_order_acquire));
}


/*
 * Append a singly linked list entry to the tail. The linked list iteration
 * is not atomic, but the final store is, with release semantics.
 */
static inline void
slist_add_tail_atomic(struct slist_node **head, struct slist_node *node)
{
        while (*head) {
                head = &(*head)->next;
        }

        atomic_write(head, node, memory_order_release);
}


/*
 * Remove the head of a singly linked list atomically.
 */
static inline struct slist_node *
slist_del_head_atomic(struct slist_node **head)
{
        struct slist_node *ret, *next;
        ret = atomic_read(head, memory_order_acquire);
        do {
                if (!ret) {
                        break;
                }
                next = atomic_read(&ret->next, memory_order_acquire);
        } while (!atomic_compare_exchange_strong(head, &ret, next, memory_order_release, memory_order_acquire));

        return ret;
}


/* Remove and return an element from the head */
static inline struct slist_node *
slist_del_head(struct slist_node **head)
{
        struct slist_node *ret = *head;
        if (ret) {
                *head = ret->next;
        }
        return ret;
}


/* Remove an element from an arbitrary position */
static inline void
slist_del(struct slist_node **head, struct slist_node *node)
{
        struct slist_node **nullify = head;

        while (*nullify != node) {
                nullify = &((*nullify)->next);
        }

        *nullify = node->next;
}


#define for_each_slist_entry(head, entry)                                      \
        for (struct slist_node *entry = (head); entry; entry = entry->next)


#define for_each_slist_entry_atomic(head, entry)                                \
        for (struct slist_node *entry = atomic_read(&head, memory_order_acquire);\
             entry;                                                             \
             entry = atomic_read(&entry->next, memory_order_acquire))           \

