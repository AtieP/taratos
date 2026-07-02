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


#include <lib/defs.h>


/* Binary Search Tree implementation. */


struct bst_node {
        struct bst_node *left, *right, *parent;
};


#define bst_entry(var, type, offset) ((type *) ((void *) (var) - offsetof(type, offset)))


/*
 * -1: l < r
 *  0: l = r
 *  1: l > r
 */
typedef int (*bst_node_cmp_t)(struct bst_node *l, struct bst_node *r);


static inline void
bst_node_init(struct bst_node *node)
{
        node->left = nullptr;
        node->right = nullptr;
        node->parent = nullptr;
}


static inline void
bst_node_insert(struct bst_node **root, struct bst_node *node, bst_node_cmp_t cmp)
{
        struct bst_node **ptr = root, *parent = nullptr;
        int c;

        while (*ptr) {
                c = cmp(node, *ptr);
                parent = *ptr;
                if (c < 0) {
                        ptr = &parent->left;
                } else {
                        ptr = &parent->right;
                }
        }

        node->parent = parent;
        node->left = nullptr;
        node->right = nullptr;
        *ptr = node;
}


static inline void
bst_node_delete(struct bst_node **root, struct bst_node *node)
{
        struct bst_node **ptr, *parent = node->parent, *child, *leftmost;

        if (!parent) {
                ptr = root;
        } else {
                ptr = parent->left == node ? &parent->left : &parent->right;
        }

        if (!node->left && !node->right) {
                *ptr = nullptr;
                return;
        }

        if ((!node->left && node->right) || (node->left && !node->right)) {
                child = node->left ? node->left : node->right;
                child->parent = parent;
                *ptr = child;
                return;
        }

        leftmost = node->right;
        while (leftmost->left) {
                leftmost = leftmost->left;
        }

        if (leftmost->parent != node) {
                leftmost->parent->left = leftmost->right;
                if (leftmost->right) {
                        leftmost->right->parent = leftmost->parent;
                }
                leftmost->right = node->right;
                leftmost->right->parent = leftmost;
        }

        leftmost->left = node->left;
        leftmost->left->parent = leftmost;

        leftmost->parent = node->parent;

        *ptr = leftmost;

        node->left = nullptr;
        node->right = nullptr;
        node->parent = nullptr;
}

