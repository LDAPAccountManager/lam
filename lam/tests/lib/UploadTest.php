<?php
namespace LAM\UPLOAD;

use LAM\TYPES\ConfiguredType;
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

require_once __DIR__ . '/../../lib/upload.inc';

/**
 * Checks the CSV file returned after an upload.
 */
class UploadTest extends TestCase {

	protected function tearDown(): void {
		Uploader::cleanSession();
		parent::tearDown();
	}

	public function testWriteResults(): void {
		$_SESSION['mass_generateUserNames'] = true;
		$_SESSION['mass_ids'] = array_flip(['reference', 'posixAccount_password', 'posixAccount_additionalGroups', 'customToken']);
		$_SESSION['mass_data'] = lamEncrypt(json_encode([
			['A', 'secret', 'group1,group2', 'token'],
			['=1+1', 'secret', 'group2', 'token'],
			["\t@name", 'secret', '', 'token']
		]));
		$_SESSION['mass_accounts'] = lamEncrypt(json_encode([[], ['uid' => 'unused'], []]));
		$_SESSION['mass_results'] = lamEncrypt(json_encode([
			['status' => 'created', 'uid' => 'mmaier5', 'home' => '/users/mmaier5'],
			['status' => 'failed', 'reason' => 'add'],
			['status' => 'skipped', 'reason' => 'preAction']
		]));
		$uploader = new Uploader(new ConfiguredType(null, 'user', 'user'));
		$stream = fopen('php://memory', 'w+');
		$uploader->writeResults($stream);
		rewind($stream);
		$this->assertSame(['row', 'reference', 'posixAccount_additionalGroups', 'posixAccount_userName',
			'posixAccount_homedir', 'ldapReason', 'ldapStatus'], fgetcsv($stream, escape: ''));
		$this->assertSame(['2', 'A', 'group1,group2', 'mmaier5', '/users/mmaier5', '', 'created'], fgetcsv($stream, escape: ''));
		$this->assertSame(['3', "'=1+1", 'group2', '', '', 'add', 'failed'], fgetcsv($stream, escape: ''));
		$this->assertSame(['4', "'\t@name", '', '', '', 'preAction', 'skipped'], fgetcsv($stream, escape: ''));
		$this->assertFalse(fgetcsv($stream, escape: ''));
		fclose($stream);
	}

}
