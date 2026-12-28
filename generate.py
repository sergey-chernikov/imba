import argparse
import os
import platform
import shutil
import subprocess
import sys
sys.path.insert(0, 'ConvoLib')
sys.path.insert(0, os.path.join('ConvoLib', 'build_deps'))

from build_deps.libbtc_settings              import LibBTC
from build_deps.capn_settings                import CapnSettings
from build_deps.curl_settings                import CurlSettings
from build_deps.jom_settings                 import JomSettings
from build_deps.nlohmann_json_settings       import NLohmannJson
from build_deps.openssl_settings             import OpenSslSettings
from build_deps.settings                     import Settings
from build_deps.spdlog_settings              import SpdlogSettings
from build_deps.sqlite_settings              import SqliteSettings
from build_deps.websockets_settings          import WebsocketsSettings

def generate_project(build_mode, build_tests, cmake_flags, build_with_dev_tools, build_3rdparty_only):
   project_settings = Settings(build_mode)
   project_settings.set_server_build_settings()

   print('Checking 3rd party components')
   print('Build mode        : ' + project_settings.get_build_mode())
   print('CMake generator   : ' + project_settings.get_cmake_generator())
   print('Download path     : ' + project_settings.get_downloads_dir())
   print('Install dir       : ' + project_settings.get_common_build_dir())
   print('Build test tools  : ' + str(build_tests))
   print('Build dev tools   : ' + str(build_with_dev_tools))

   required_3rdparty = []
   if project_settings._is_windows:
      required_3rdparty += [
         JomSettings(project_settings),
         OpenSslSettings(project_settings),
         CurlSettings(project_settings),
         SqliteSettings(project_settings),
         WebsocketsSettings(project_settings)
      ]

   required_3rdparty += [
      LibBTC(project_settings),
      CapnSettings(project_settings),
      SpdlogSettings(project_settings),
      NLohmannJson(project_settings),
      ]

#   if build_tests:
#      required_3rdparty.append(GtestSettings(project_settings))

   for component in required_3rdparty:
      if not component.config_component():
         print('FAILED to build ' + component.get_package_name() + '. Cancel project generation')
         return 1

   print('3rd party components ready')
   os.chdir(project_settings.get_project_root())

   build_dir = os.path.join(os.getcwd(), build_mode)

   if os.path.isfile(build_dir):
      os.remove(build_dir)
   elif os.path.isdir(build_dir):
      shutil.rmtree(build_dir)

   os.makedirs(build_dir)
   os.chdir(build_dir)

   if build_3rdparty_only:
      return 0

   command = []

   command.append('cmake')
   command.append('..')
   command.append('-G')
   command.append( project_settings.get_cmake_generator())
   if build_mode == 'debug':
      command.append('-DCMAKE_BUILD_TYPE=Debug')
      if project_settings._is_windows:
         command.append('"-DCMAKE_CXX_FLAGS_DEBUG=/D_DEBUG /MTd /Zi /Ob0 /Od /RTC1"')
         command.append('-DCMAKE_CONFIGURATION_TYPES=Debug')
   else:
      command.append('-DCMAKE_BUILD_TYPE=Release')
      if project_settings._is_windows:
         command.append('"-DCMAKE_CXX_FLAGS_RELEASE=/MT /O2 /Ob2 /DNDEBUG"')
         command.append('-DCMAKE_CONFIGURATION_TYPES=Release')

   if build_tests:
      command.append('-DBUILD_TESTS=1')

   if build_with_dev_tools:
      command.append('-DBUILD_DEV_TOOLS=1')

   # to remove cmake 3.10 dev warnings
   command.append('-Wno-dev')

   if cmake_flags != None:
      for flag in cmake_flags.split():
         command.append(flag)

   if project_settings._is_windows:
       command.append('-A x64')
       cmdStr = r' '.join(command)
       result = subprocess.call(cmdStr)
   else:
       result = subprocess.call(command)

   if result == 0:
      print('Project generated to: ' + build_dir)
      return 0
   else:
      print('Cmake failed')
      return 1

if __name__ == '__main__':
   input_parser = argparse.ArgumentParser()
   input_parser.add_argument('build_mode',
                             help='Build mode to be used by the project generator',
                             nargs='?',
                             action='store',
                             default='release',
                             choices=['debug', 'release'])
   input_parser.add_argument('--test',
                             help='Select to also build tests',
                             action='store_true')
   input_parser.add_argument('--cmake-flags',
                             action='store',
                             type=str,
                             help='Additional CMake flags. Example: "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_FLAGS=-fuse-ld=gold"')
   input_parser.add_argument('--build_3rdparty_only',
                             help='Build only 3rd party components',
                             action='store_true',
                             default=False)

   args = input_parser.parse_args()
   sys.exit(generate_project(args.build_mode, args.test, args.cmake_flags, False, args.build_3rdparty_only))
