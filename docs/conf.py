# Configuration file for the Sphinx documentation builder.
#
# For the full list of built-in configuration values, see the documentation:
# https://www.sphinx-doc.org/en/master/usage/configuration.html

# -- Project information -----------------------------------------------------
# https://www.sphinx-doc.org/en/master/usage/configuration.html#project-information

import os

project = 'taratos'
copyright = '%Y, Daniel Paziyski'
author = 'Daniel Paziyski'

# -- General configuration ---------------------------------------------------
# https://www.sphinx-doc.org/en/master/usage/configuration.html#general-configuration

extensions = ['breathe']

templates_path = ['_templates']
exclude_patterns = ['_build', 'Thumbs.db', '.DS_Store']

# -- Options for HTML output -------------------------------------------------
# https://www.sphinx-doc.org/en/master/usage/configuration.html#options-for-html-output

html_theme = 'alabaster'
html_static_path = ['_static']

# -- Extensions --------------------------------------------------------------

breathe_projects = {
        'taratos': './xml'
}

breathe_default_project = 'taratos'

## -- GitHub actions ---------------------------------------------------------

if os.environ.get("GITHUB_ACTIONS"):
        html_baseurl = "https://atiep.github.io/taratos/"
else:
        pass