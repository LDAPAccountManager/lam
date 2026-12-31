<?php
use PHPUnit\Framework\TestCase;
/*

  This code is part of LDAP Account Manager (http://www.ldap-account-manager.org/)

  This program is free software; you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation; either version 2 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program; if not, write to the Free Software
  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

*/

include_once __DIR__ . '/../../../lib/baseModule.inc';
include_once __DIR__ . '/../../../lib/modules.inc';
include_once __DIR__ . '/../../../lib/modules/posixAccount.inc';

/**
 * Checks the user names assigned during file upload.
 */
class PosixAccountUploadTest extends TestCase {

	private function generateNames(array &$rows, string $format = '@givenname@%sn%'): array {
		$module = new class('user') extends posixAccount {
			public function get_metaData(): array {
				return [];
			}

			public function generate(array &$rows, string $format): array {
				$this->moduleSettings['posixAccount_user_userNameSuggestion'] = [$format];
				$accounts = [
					['givenName' => 'Maximilian', 'sn' => 'Maier'],
					['givenName' => 'Maria', 'sn' => 'Maier'],
					['givenName' => 'Matthias', 'sn' => 'Maier']
				];
				$users = ['mmaier' => 'uid=mmaier,dc=example', 'mmaier2' => 'uid=mmaier2,dc=example'];
				return $this->generateUploadUserNames($rows, 0, $accounts, $users, 'user');
			}
		};
		return $module->generate($rows, $format);
	}

	public function testSameSuggestion(): void {
		$rows = [[''], [''], ['']];
		$this->assertSame([], $this->generateNames($rows));
		$this->assertSame([['mmaier3'], ['mmaier4'], ['mmaier5']], $rows);
	}

	public function testNameInLastRow(): void {
		$rows = [[''], [''], ['mmaier3']];
		$this->assertSame([], $this->generateNames($rows));
		$this->assertSame([['mmaier4'], ['mmaier5'], ['mmaier3']], $rows);
	}

	public function testConfiguredFormat(): void {
		$rows = [['']];
		$this->assertSame([], $this->generateNames($rows, '%sn%.%givenname%'));
		$this->assertSame([['maier.maximilian']], $rows);
	}

	public function testExistingUserName(): void {
		$rows = [['MMAIER']];
		$this->assertSame('ERROR', $this->generateNames($rows)[0][0]);
		$this->assertSame([['MMAIER']], $rows);
	}

}
