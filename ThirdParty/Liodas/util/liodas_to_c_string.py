#!/usr/bin/env python
# coding: utf-8

import argparse
import glob
import os.path
import re

# The source for the Liodas modules that are built into the VM or CLI are turned
# include C string literals. This way they can be compiled directly into the
# code so that file IO is not needed to find and read them.
#
# These string literals are stored in files with a ".liodas.inc" extension and
# #included directly by other source files. This generates a ".liodas.inc" file
# given a ".liodas" module.

PREAMBLE = """// Generated automatically from {0}. Do not edit.
static const char* {1}ModuleSource =
{2};
"""

def liodas_to_c_string(input_path, liodas_source_lines, module):
  liodas_source = ""
  for line in liodas_source_lines:
    line = line.replace("\\", "\\\\")
    line = line.replace('"', "\\\"")
    line = line.replace("\n", "\\n\"")
    if liodas_source: liodas_source += "\n"
    liodas_source += '"' + line

  return PREAMBLE.format(input_path, module, liodas_source)


def main():
  parser = argparse.ArgumentParser(
      description="Convert a Liodas library to a C string literal.")
  parser.add_argument("output", help="The output file to write")
  parser.add_argument("input", help="The source .liodas file")

  args = parser.parse_args()

  with open(args.input, "r") as f:
    liodas_source_lines = f.readlines()

  module = os.path.splitext(os.path.basename(args.input))[0]
  module = module.replace("opt_", "")
  module = module.replace("liodas_", "")

  c_source = liodas_to_c_string(args.input, liodas_source_lines, module)

  with open(args.output, "w") as f:
    f.write(c_source)


main()
